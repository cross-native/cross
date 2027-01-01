// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/machine_transform.hpp"
#include "backend/native/variable_locations.hpp"
#include "common/control_flow.hpp"
#include "middle/mir_permutation.hpp"
#include "target/x86_64/abi.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"
#include "target/x86_64/select_operations.hpp"
#include "target/x86_64/vector_forms.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

namespace {

DoubleConstantSelect double_constant_select(
    const Subtarget& subtarget, const CompilerOptions& options,
    std::uint64_t truth, std::uint64_t falsity) {
    using I = Instruction;
    const auto difference = truth ^ falsity;
    const auto mask = double_select_mask(difference);
    const bool size = options.optimize_for == OptimizationGoal::Size ||
                      options.optimize_for == OptimizationGoal::MinimumSize;
    const bool pool = double_literal_pool(options);
    const auto cost = [&](I instruction, unsigned bytes) {
        return size ? bytes : subtarget.latency(instruction);
    };
    const auto load = [&](std::uint64_t bits) {
        if (bits <= std::numeric_limits<std::uint32_t>::max())
            return cost(I::Movl, 5);
        if (std::in_range<std::int32_t>(static_cast<std::int64_t>(bits)))
            return cost(I::Movq, 7);
        return cost(I::Movabsq, 10);
    };
    const auto fp_load = [&](std::uint64_t bits) {
        if (bits == 0) return cost(I::Xorpd, 4);
        return pool ? cost(I::Movsd, 8) : cost(I::Movabsq, 10) + cost(I::Movd, 5);
    };
    const auto blend = select_instructions(subtarget, {64, true, false});
    auto best_cost = fp_load(falsity) + fp_load(truth) +
        (size ? 4U : 1U); // Boolean zero extension.
    for (const auto id : blend) {
        best_cost += size ? (id == I::Negq ? 3U : id == I::Vblendvpd ? 6U : 5U)
                          : subtarget.latency(id);
    }
    auto form = DoubleConstantSelect::Blend;
    const auto consider = [&](DoubleConstantSelect candidate, unsigned price) {
        if (price < best_cost ||
            (price == best_cost && form == DoubleConstantSelect::ConditionalMove &&
             candidate == DoubleConstantSelect::MaskedXor)) {
            form = candidate;
            best_cost = price;
        }
    };
    const auto transfer = cost(I::Movd, 5);
    if (subtarget.has_instruction(I::Cmovneq)) {
        consider(DoubleConstantSelect::ConditionalMove, load(truth) + load(falsity) +
                 cost(I::Testb, 3) + cost(I::Cmovneq, 4) + transfer);
    }
    const bool immediate =
        std::in_range<std::int32_t>(static_cast<std::int64_t>(mask.bits)) ||
        mask.bits <= std::numeric_limits<std::uint32_t>::max();
    if (immediate) {
        auto price = cost(I::Movzbl, 4) + transfer;
        if (mask.bits != 1) price += cost(I::Negq, 3) + cost(I::Andq, 6);
        if (mask.shift != 0) price += cost(I::Shlq, 4);
        if (falsity != 0) price += load(falsity) + cost(I::Xorq, 3);
        consider(DoubleConstantSelect::MaskedXor, price);
    }
    return form;
}

} // namespace

void MachineLowerer::split_loop_guards(std::span<const unsigned> users) {
    if (!options_.reorder_blocks || !options_.machine_combine || !options_.machine_dce ||
        options_.optimize_for != OptimizationGoal::Speed) return;

    const auto issue = [&](std::string_view mnemonic) {
        const auto id = find_instruction_cost(subtarget_.target(), mnemonic);
        return id ? subtarget_.instruction_cost(*id).issue : 1U;
    };
    // Both compares are still available. Pay for another Jcc and allow
    // one explicit transfer if placement cannot make both tests adjacent.
    const bool bounds = issue("jae") + issue("jmp") <
                        2 * issue("setb") + issue("andl") + issue("testb");
    const bool exclusions = issue("je") + issue("jmp") <
                            2 * issue("setne") + issue("andb") + issue("testb");
    if (!bounds && !exclusions) return;

    std::vector<unsigned> depths;
    EdgeCounts odds;
    const auto count = current_.blocks.size();
    for (std::size_t index = 0; index < count; ++index) {
        auto& owner = current_.blocks[index];
        if (owner.instructions.size() < 4 || owner.successors.size() != 2 ||
            owner.successors[0] == owner.successors[1] || owner.count) continue;
        auto& branch = owner.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.condition_predicate != Opcode::None ||
            branch.operands.size() != 3 || branch.uses.size() != 1) continue;

        const auto definition = [&](machine::Register value) -> const machine::Instruction* {
            if (value.kind != machine::RegisterKind::Virtual || users[value.id] != 1)
                return nullptr;
            const auto it = std::ranges::find_if(owner.instructions, [&](const auto& op) {
                return op.defs.size() == 1 && op.defs.front() == value;
            });
            return it == owner.instructions.end() ? nullptr : &*it;
        };
        const auto* combined = definition(branch.uses.front());
        if (!combined || combined->opcode != Opcode::And || combined->uses.size() != 2 ||
            !speculatable_guard_instruction(*combined)) continue;

        // Split paired unsigned bounds or two exclusions of one value.
        const auto comparison = [&](machine::Register value) -> const machine::Instruction* {
            const auto* op = definition(value);
            if (!op || (binary_base_opcode(op->opcode) != Opcode::CmpUlt &&
                        binary_base_opcode(op->opcode) != Opcode::CmpNe) ||
                !speculatable_guard_instruction(*op) ||
                op->uses.empty() || op->uses.front().mode.bits > 64 ||
                op->operands.size() != 2 ||
                !std::ranges::all_of(op->uses, [](auto reg) {
                    return reg.kind == machine::RegisterKind::Virtual;
                })) return nullptr;
            return op;
        };
        const auto* first = comparison(combined->uses.front());
        const auto* second = comparison(combined->uses.back());
        if (!first || !second) continue;
        const auto kind = binary_base_opcode(first->opcode);
        if (kind != binary_base_opcode(second->opcode)) continue;
        if (kind == Opcode::CmpUlt && !bounds) continue;
        if (kind == Opcode::CmpNe && (!exclusions || first->uses.front() != second->uses.front())) continue;

        const auto stay = owner.successors[0];
        const auto leave = owner.successors[1];
        if (depths.empty()) {
            depths = native::loop_depths(current_);
            odds = native::estimated_edge_probabilities(current_);
        }
        // A strongly biased loop guard keeps the additional branch
        // predictable. Its exit has no separate edge-copy program.
        const auto exit_odds = native::edge_probability(odds, owner.id.value, leave.value);
        if (depths[stay.value] < depths[index] || depths[leave.value] >= depths[index] ||
            exit_odds > branch_certain / 4 ||
            std::ranges::any_of(current_.blocks[leave.value].instructions, phi_instruction)) continue;

        const machine::BlockId second_id{static_cast<std::uint32_t>(current_.blocks.size())};
        const auto fuse = [](machine::Instruction& dest, const machine::Instruction& cmp,
                             machine::BlockId truth, machine::BlockId falsity) {
            dest.condition_predicate = cmp.opcode;
            dest.uses = cmp.uses;
            dest.operands = {cmp.operands[0], machine::BlockOperand{truth},
                             machine::BlockOperand{falsity}, cmp.operands[1]};
        };
        machine::Block continuation;
        continuation.id = second_id;
        continuation.location = branch.location;
        continuation.label = "guard.continue";
        continuation.reachable = owner.reachable;
        continuation.predecessors = {owner.id};
        continuation.successors = {stay, leave};
        continuation.instructions = {branch};
        fuse(continuation.instructions.back(), *second, stay, leave);
        fuse(branch, *first, second_id, leave);
        owner.successors[0] = second_id;

        // Preserve the combined exit estimate when laying out the tests.
        const auto first_stay = branch_certain - exit_odds / 2;
        owner.prediction = BranchPrediction{second_id.value, leave.value, first_stay};
        continuation.prediction = BranchPrediction{
            stay.value, leave.value, (branch_certain - exit_odds) * branch_certain / first_stay};

        auto& inside = current_.blocks[stay.value];
        std::ranges::replace(inside.predecessors, owner.id, second_id);
        for (auto& phi : inside.instructions) {
            if (!phi_instruction(phi)) continue;
            for (auto& operand : phi.operands) {
                auto* edge = std::get_if<machine::BlockOperand>(&operand);
                if (edge && edge->target == owner.id) edge->target = second_id;
            }
        }
        current_.blocks[leave.value].predecessors.push_back(second_id);
        current_.layout.push_back(second_id);
        current_.blocks.push_back(std::move(continuation));
    }
}

bool MachineLowerer::speculatable_guard_instruction(const machine::Instruction& op) {
    return op.kind == machine::InstructionKind::Target &&
           !op.patch && !op.has_side_effects && !op.may_load && !op.may_store &&
           !op.may_trap && op.clobbers.empty() && op.register_reservations.empty();
}

void MachineLowerer::fuse_compare_branches() {
    if (!options_.compare_branch_fusion && !hir_.function(current_.source).naked) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    if (options_.optimize_for == OptimizationGoal::Speed) {
        // Hoisting a comparison may keep its boolean live across a loop.
        // Compare at its only branch when the operand is live there anyway.
        std::unordered_map<std::uint32_t, machine::Block*> branches;
        for (auto& block : current_.blocks) {
            if (block.instructions.empty()) continue;
            const auto& branch = block.instructions.back();
            if (branch.kind == machine::InstructionKind::ConditionalBranch &&
                branch.condition_predicate.empty() && branch.uses.size() == 1 && branch.operands.size() == 3 &&
                branch.uses[0].kind == machine::RegisterKind::Virtual && uses[branch.uses[0].id] == 1)
                branches.emplace(branch.uses[0].id, &block);
        }
        std::optional<native::MachineLiveness> live;
        std::unordered_set<std::uint32_t> folded;
        for (auto& block : current_.blocks) {
            for (const auto& op : block.instructions) {
                if (op.defs.size() != 1 || op.defs[0].kind != machine::RegisterKind::Virtual ||
                    op.uses.size() != 1 || op.uses[0].kind != machine::RegisterKind::Virtual ||
                    op.uses[0].mode.bits > 64 || op.operands.size() != 2 ||
                    !std::holds_alternative<machine::ImmediateOperand>(op.operands[1]) ||
                    op.patch || op.has_side_effects || op.may_load || op.may_store) continue;
                const auto base = binary_base_opcode(op.opcode);
                if ((!has_property(base, OpcodeProperty::Comparison) &&
                     !has_property(base, OpcodeProperty::Test)) ||
                    has_property(base, OpcodeProperty::Floating) || has_property(base, OpcodeProperty::Vector)) continue;
                const auto it = branches.find(op.defs[0].id);
                if (it == branches.end() || it->second == &block) continue;
                if (!live) live = native::virtual_liveness(current_, phi_instruction);
                auto& dest = *it->second;
                if (!live->blocks[live->index(dest.id)].out.contains(op.uses[0].id)) continue;
                auto& branch = dest.instructions.back();
                branch.condition_predicate = op.opcode;
                branch.uses = op.uses;
                branch.operands[0] = op.operands[0];
                branch.operands.push_back(op.operands[1]);
                folded.insert(op.defs[0].id);
            }
        }
        if (!folded.empty())
            for (auto& block : current_.blocks)
                std::erase_if(block.instructions, [&](const auto& op) {
                    return op.defs.size() == 1 && op.defs[0].kind == machine::RegisterKind::Virtual &&
                        folded.contains(op.defs[0].id);
                });
    }
    for (auto& block : current_.blocks) {
        if (block.instructions.empty()) continue;
        auto& terminator = block.instructions.back();
        if (terminator.kind !=
                machine::InstructionKind::ConditionalBranch ||
            terminator.uses.size() != 1 ||
            terminator.uses.front().kind !=
                machine::RegisterKind::Virtual ||
            uses[terminator.uses.front().id] != 1) {
            continue;
        }
        const auto condition = terminator.uses.front();
        const auto definition = std::find_if(
            block.instructions.begin(), block.instructions.end() - 1,
            [&](const machine::Instruction& instruction) {
                return instruction.defs.size() == 1 &&
                       instruction.defs.front() == condition;
            });
        if (definition == block.instructions.end() - 1 ||
            definition->kind != machine::InstructionKind::Target ||
            definition->uses.empty() ||
            definition->uses.front().mode.bits > 64 ||
            definition->patch || definition->has_side_effects) {
            continue;
        }
        const auto base = binary_base_opcode(definition->opcode);
        const bool comparison =
            has_property(base, OpcodeProperty::Comparison) &&
            !has_property(base, OpcodeProperty::Floating) &&
            !has_property(base, OpcodeProperty::Vector);
        const bool iszero = definition->opcode == Opcode::Iszero;
        // An ordered relational f32/f64 comparison branches on the
        // flags of COMISS/COMISD, which leave every such test false on
        // an unordered pair. An equality takes a second branch on it.
        const bool floating =
            (definition->opcode == Opcode::FcmpGt ||
             definition->opcode == Opcode::FcmpGe ||
             definition->opcode == Opcode::FcmpLt ||
             definition->opcode == Opcode::FcmpLe ||
             definition->opcode == Opcode::FcmpEq ||
             definition->opcode == Opcode::FcmpNe) &&
            definition->uses.size() == 2 &&
            definition->operands.size() == 2;
        if (!comparison && !iszero && !floating && !has_property(base, OpcodeProperty::Test)) continue;
        if (floating) {
            const auto truth = terminator.operands[1];
            const auto falsity = terminator.operands[2];
            terminator.condition_predicate = definition->opcode;
            terminator.uses = definition->uses;
            terminator.operands = {definition->operands[0], truth, falsity,
                                   definition->operands[1]};
            terminator.clobbers = definition->clobbers;
            // No condition byte, so no scratch for its parity.
            std::erase_if(terminator.clobbers, [](machine::Register reg) {
                return reg.id == fixed_gpr("rdx", machine::i64).id;
            });
            for (const auto name : {"xmm0", "xmm1"}) {
                append_fixed_clobber(terminator, name, machine::i128);
            }
            block.instructions.erase(definition);
            continue;
        }

        const auto truth = terminator.operands[1];
        const auto falsity = terminator.operands[2];
        if (iszero && definition->uses.size() == 1) {
            const auto reduced = definition->uses.front();
            const auto reduction_definition = std::find_if(
                block.instructions.begin(), definition,
                [&](const machine::Instruction& instruction) {
                    return instruction.defs.size() == 1 &&
                           instruction.defs.front() == reduced;
                });
            const auto* initial = reduction_definition != definition &&
                    !reduction_definition->operands.empty()
                ? std::get_if<machine::ImmediateOperand>(
                      &reduction_definition->operands.front())
                : nullptr;
            const auto* shape = reduction_definition != definition &&
                    !reduction_definition->operands.empty()
                ? std::get_if<machine::ImmediateOperand>(
                      &reduction_definition->operands.back())
                : nullptr;
            if (reduced.kind == machine::RegisterKind::Virtual &&
                reduced.id < uses.size() && uses[reduced.id] == 1 &&
                reduction_definition != definition &&
                reduction_definition->opcode == Opcode::VreduceOr &&
                reduction_definition->uses.size() == 1 &&
                reduction_definition->uses.front().mode.bits <= 256 &&
                reduction_definition->operands.size() >= 3 && initial &&
                initial->value == 0 && initial->high == 0 && shape &&
                subtarget_.has_feature(Feature::Avx)) {
                const auto mask = reduction_definition->uses.front();
                const auto comparison_definition = std::find_if(
                    block.instructions.begin(), reduction_definition,
                    [&](const machine::Instruction& instruction) {
                        return instruction.defs.size() == 1 &&
                               instruction.defs.front() == mask;
                    });
                const bool fold_comparison =
                    mask.kind == machine::RegisterKind::Virtual &&
                    uses[mask.id] == 1 &&
                    comparison_definition != reduction_definition &&
                    comparison_definition->kind ==
                        machine::InstructionKind::Target &&
                    has_property(comparison_definition->opcode,
                                 OpcodeProperty::Comparison) &&
                    has_property(comparison_definition->opcode,
                                 OpcodeProperty::Vector) &&
                    !has_property(comparison_definition->opcode,
                                  OpcodeProperty::Floating) &&
                    comparison_definition->uses.size() == 2 &&
                    comparison_definition->operands.size() >= 3 &&
                    comparison_definition->defs.front().mode.bits ==
                        mask.mode.bits &&
                    !comparison_definition->patch &&
                    !comparison_definition->may_load &&
                    !comparison_definition->may_store &&
                    !comparison_definition->has_side_effects;
                if (fold_comparison) {
                    terminator.condition_predicate = Opcode::VcmpNone;
                    terminator.uses = comparison_definition->uses;
                    terminator.operands = {
                        comparison_definition->operands[0], truth,
                        falsity, comparison_definition->operands[1],
                        machine::ImmediateOperand{
                            comparison_definition->opcode.value, 0,
                            machine::i32, false},
                        comparison_definition->operands.back()};
                    terminator.clobbers = comparison_definition->clobbers;
                    // XMM0/XMM1 are explicit operand/result scratches in
                    // the compare emitter and remain available to the
                    // allocator.  XMM2 and RAX are implicit helpers for
                    // sign bias/inversion and must be modeled here.
                    for (const auto name :
                         {"xmm0", "xmm1", "xmm2", "rax"}) {
                        const auto* scratch = find_register_view(name);
                        if (!scratch) continue;
                        const auto mode = scratch->register_class ==
                                                  RegisterClass::simd
                            ? machine::i128
                            : machine::i64;
                        terminator.clobbers.push_back(
                            machine::Register::physical_register(
                                {scratch->storage_id}, mode));
                    }
                } else {
                    terminator.condition_predicate = Opcode::VtestNone;
                    terminator.uses = reduction_definition->uses;
                    terminator.operands = {
                        reduction_definition->operands[1], truth,
                        falsity,
                        reduction_definition->operands.back()};
                }
                block.instructions.erase(definition);
                block.instructions.erase(reduction_definition);
                if (fold_comparison) {
                    block.instructions.erase(comparison_definition);
                }
                continue;
            }
        }
        const bool equality = (base == Opcode::CmpEq || base == Opcode::CmpNe) &&
            has_property(definition->opcode, OpcodeProperty::Immediate) &&
            definition->operands.size() >= 2;
        if ((iszero || equality) && definition->uses.size() == 1) {
            const auto* zero = std::get_if<machine::ImmediateOperand>(
                &definition->operands.back());
            const auto masked = definition->uses.front();
            const auto mask_definition = std::find_if(
                block.instructions.begin(), definition,
                [&](const machine::Instruction& instruction) {
                    return instruction.defs.size() == 1 &&
                           instruction.defs.front() == masked;
                });
            const bool single_use = (iszero || (zero && !zero->value && !zero->high)) &&
                masked.kind == machine::RegisterKind::Virtual && uses[masked.id] == 1 &&
                mask_definition != definition && !mask_definition->patch &&
                !mask_definition->has_side_effects;
            // A comparison produces zero or one. Testing that byte
            // against zero can use the original integer flags directly.
            if (single_use && mask_definition->kind == machine::InstructionKind::Target &&
                !mask_definition->may_load && !mask_definition->uses.empty() &&
                mask_definition->uses.front().mode.bits <= 64) {
                const auto pred = binary_base_opcode(mask_definition->opcode);
                if ((has_property(pred, OpcodeProperty::Comparison) ||
                     has_property(pred, OpcodeProperty::Test)) &&
                    !has_property(pred, OpcodeProperty::Floating) &&
                    !has_property(pred, OpcodeProperty::Vector)) {
                    terminator.condition_predicate = mask_definition->opcode;
                    terminator.uses = mask_definition->uses;
                    terminator.operands = {mask_definition->operands.front(), truth, falsity};
                    terminator.operands.insert(terminator.operands.end(),
                        mask_definition->operands.begin() + 1, mask_definition->operands.end());
                    if (iszero || base == Opcode::CmpEq) {
                        std::swap(terminator.operands[1], terminator.operands[2]);
                        std::swap(block.successors[0], block.successors[1]);
                    }
                    block.instructions.erase(definition);
                    block.instructions.erase(mask_definition);
                    continue;
                }
            }
            if (!iszero && single_use && mask_definition->opcode == Opcode::AndImm &&
                mask_definition->uses.size() == 1 &&
                mask_definition->operands.size() >= 2) {
                terminator.condition_predicate =
                    base == Opcode::CmpEq ? Opcode::TestEqImm
                                         : Opcode::TestNeImm;
                terminator.uses = mask_definition->uses;
                terminator.operands = {
                    mask_definition->operands.front(), truth, falsity,
                    mask_definition->operands.back()};
                block.instructions.erase(definition);
                block.instructions.erase(mask_definition);
                continue;
            }
        }
        terminator.condition_predicate = iszero
            ? machine::TargetOpcodeId{Opcode::CmpEqImm}
            : definition->opcode;
        terminator.uses = definition->uses;
        terminator.operands.clear();
        terminator.operands.push_back(definition->operands.front());
        terminator.operands.push_back(truth);
        terminator.operands.push_back(falsity);
        if (iszero) {
            terminator.operands.push_back(
                machine::ImmediateOperand{
                    0, 0, definition->uses.front().mode, false});
        } else {
            terminator.operands.insert(
                terminator.operands.end(),
                definition->operands.begin() + 1,
                definition->operands.end());
        }
        block.instructions.erase(definition);
    }

    if (!options_.machine_combine || options_.optimize_for != OptimizationGoal::Speed) return;
    split_loop_guards(uses);
    // BT puts bit (index modulo width) in CF. Its memory form uses the
    // high index bits to address adjacent words, so select registers only.
    for (auto& block : current_.blocks) {
        auto& code = block.instructions;
        if (code.size() < 2) continue;
        auto& branch = code.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            (branch.condition_predicate != Opcode::TestEqImm &&
             branch.condition_predicate != Opcode::TestNeImm) || branch.uses.size() != 1) continue;
        const auto* mask = std::get_if<machine::ImmediateOperand>(&branch.operands.back());
        const auto value = branch.uses.front();
        const auto& shift = code[code.size() - 2];
        if (!mask || mask->value != 1 || mask->high || value.kind != machine::RegisterKind::Virtual ||
            uses[value.id] != 1 || (value.mode.bits != 32 && value.mode.bits != 64) ||
            (shift.opcode != Opcode::ShrU && shift.opcode != Opcode::ShrS) ||
            shift.defs.size() != 1 || shift.defs.front() != value || shift.uses.size() != 2 ||
            shift.patch || shift.has_side_effects) continue;
        const bool wide = value.mode.bits == 64;
        const bool logical = shift.opcode == Opcode::ShrU;
        const auto bt = wide ? Instruction::Btq : Instruction::Btl;
        const auto right = selects_bmi2_shifts(subtarget_)
            ? (logical ? (wide ? Instruction::Shrxq : Instruction::Shrxl)
                       : (wide ? Instruction::Sarxq : Instruction::Sarxl))
            : (logical ? (wide ? Instruction::Shrq : Instruction::Shrl)
                       : (wide ? Instruction::Sarq : Instruction::Sarl));
        if (!subtarget_.has_instruction(bt) ||
            subtarget_.latency(bt) > subtarget_.latency(right) + subtarget_.latency(Instruction::Testb))
            continue;
        branch.condition_predicate = branch.condition_predicate == Opcode::TestEqImm
            ? Opcode::BitClear : Opcode::BitSet;
        branch.uses = shift.uses;
        branch.operands.front() = shift.operands.front();
        branch.operands.back() = shift.operands.back();
        code.erase(code.end() - 2);
    }
}

void MachineLowerer::hoist_vector_comparison_sign_masks() {
    if (!options_.vector_combine || !options_.expensive_optimizations ||
        options_.optimize_for != OptimizationGoal::Speed ||
        !subtarget_.has_feature(Feature::Avx2) ||
        current_.entry.value >= current_.blocks.size()) {
        return;
    }

    const auto mask_key = [&](const machine::Instruction& instruction)
        -> std::optional<std::uint64_t> {
        if (instruction.kind !=
                machine::InstructionKind::ConditionalBranch ||
            instruction.condition_predicate != Opcode::VcmpNone ||
            instruction.uses.size() != 2 ||
            instruction.operands.size() < 6 ||
            (instruction.uses.front().mode.bits != 128 &&
             instruction.uses.front().mode.bits != 256)) {
            return std::nullopt;
        }
        const auto* encoded =
            std::get_if<machine::ImmediateOperand>(
                &instruction.operands[instruction.operands.size() - 2]);
        const auto* shape =
            std::get_if<machine::ImmediateOperand>(
                &instruction.operands.back());
        if (!encoded || !shape || shape->high >> 32U != 0 ||
            (shape->value != 8 && shape->value != 16 &&
             shape->value != 32 && shape->value != 64)) {
            return std::nullopt;
        }
        const auto opcode = decode_opcode(
            machine::TargetOpcodeId{
                static_cast<std::uint32_t>(encoded->value)});
        if (opcode != Opcode::VcmpUlt && opcode != Opcode::VcmpUle &&
            opcode != Opcode::VcmpUgt && opcode != Opcode::VcmpUge) {
            return std::nullopt;
        }
        return (static_cast<std::uint64_t>(
                    instruction.uses.front().mode.bits)
                << 32U) |
            shape->value;
    };

    struct MaskRequest {
        machine::Operand shape;
        SourceLocation location;
    };
    std::unordered_map<std::uint64_t, MaskRequest> requests;
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            const auto key = mask_key(instruction);
            if (key) {
                requests.try_emplace(
                    *key,
                    MaskRequest{instruction.operands.back(),
                                instruction.location});
            }
        }
    }
    if (requests.empty()) return;
    const auto points = insertion_points();
    if (!points.before_entry_terminator) return;

    const auto create_vector_temporary =
        [&](machine::IntegerMode mode, SourceLocation location) {
            const machine::VirtualRegisterId id{
                static_cast<std::uint32_t>(
                    current_.virtual_registers.size())};
            current_.virtual_registers.push_back(mode);
            current_.virtual_register_assignments.push_back(
                std::nullopt);
            current_.rematerialized_immediates.push_back(std::nullopt);
            current_.virtual_register_classes.push_back(
                machine::VirtualRegisterClass::Vector);
            machine::StackSlot spill;
            spill.id = {static_cast<std::uint32_t>(
                current_.stack_slots.size())};
            spill.kind = machine::StackSlotKind::Spill;
            spill.size = mode_bytes(mode);
            spill.alignment = mode_alignment(mode);
            spill.location = location;
            spill.name = "$v" + std::to_string(id.value);
            spill.spill_for = id;
            current_.stack_slots.push_back(std::move(spill));
            return machine::Register::virtual_register(id, mode);
        };

    std::unordered_map<std::uint64_t, machine::Register> masks;
    std::vector<machine::Instruction> materializers;
    for (const auto& [key, request] : requests) {
        const auto bits = static_cast<unsigned>(key >> 32U);
        const machine::IntegerMode mode{
            static_cast<std::uint16_t>(bits)};
        const auto mask = create_vector_temporary(
            mode, request.location);
        masks.emplace(key, mask);
        auto materialize = target_instruction(
            Opcode::VsignMask, request.location);
        materialize.defs.push_back(mask);
        materialize.operands.push_back(request.shape);
        const auto element_bits =
            static_cast<unsigned>(key & 0xffffffffULL);
        if (element_bits == 8) {
            if (const auto* scratch = find_register_view("xmm2")) {
                materialize.clobbers.push_back(
                    machine::Register::physical_register(
                        {scratch->storage_id}, machine::i128));
            }
        }
        materializers.push_back(std::move(materialize));
    }

    struct Definition {
        std::size_t block{};
        machine::TargetOpcodeId opcode;
    };
    std::unordered_map<std::uint32_t, Definition> definitions;
    for (std::size_t block_index = 0;
         block_index < current_.blocks.size(); ++block_index) {
        for (const auto& instruction :
             current_.blocks[block_index].instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind ==
                        machine::RegisterKind::Virtual) {
                    definitions[definition.id] = {
                        block_index, instruction.opcode};
                }
            }
        }
    }

    std::unordered_map<std::uint64_t, machine::Register> biased_values;
    Additions biases_after_definition;
    std::vector<machine::Instruction> entry_biases;
    const auto signed_comparison = [](Opcode opcode) {
        switch (opcode) {
        case Opcode::VcmpUlt: return Opcode::VcmpSlt;
        case Opcode::VcmpUle: return Opcode::VcmpSle;
        case Opcode::VcmpUgt: return Opcode::VcmpSgt;
        case Opcode::VcmpUge: return Opcode::VcmpSge;
        default: return opcode;
        }
    };
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            const auto key = mask_key(instruction);
            if (!key) continue;
            const auto mask = masks.at(*key);
            instruction.uses.push_back(mask);
            instruction.operands.insert(
                instruction.operands.end() - 2,
                register_operand(mask));
            const auto* xmm2 = find_register_view("xmm2");
            const auto* rax = find_register_view("rax");
            std::erase_if(
                instruction.clobbers,
                [&](const machine::Register& clobber) {
                    return clobber.kind ==
                               machine::RegisterKind::Physical &&
                        ((xmm2 && clobber.id == xmm2->storage_id) ||
                         (rax && clobber.id == rax->storage_id));
                });

            // On AVX2, unsigned packed comparisons are signed compares
            // after XORing each lane's sign bit.  Make those biases
            // explicit Machine IR values: an invariant splat can then be
            // biased once, while the ordinary vector-memory fold turns
            // the streamed load's bias into a memory-source VPXOR.
            const auto left_definition =
                definitions.find(instruction.uses[0].id);
            const auto right_definition =
                definitions.find(instruction.uses[1].id);
            if (left_definition == definitions.end() ||
                right_definition == definitions.end()) {
                continue;
            }
            const auto is_splat = [](machine::TargetOpcodeId opcode) {
                return opcode == Opcode::Vsplat ||
                       opcode == Opcode::VsplatConstant;
            };
            const auto is_indexed_load =
                [](machine::TargetOpcodeId opcode) {
                    return opcode == Opcode::VindexedLoad;
                };
            const bool left_splat =
                is_splat(left_definition->second.opcode);
            const bool right_splat =
                is_splat(right_definition->second.opcode);
            const bool canonical =
                (left_splat &&
                 is_indexed_load(right_definition->second.opcode)) ||
                (right_splat &&
                 is_indexed_load(left_definition->second.opcode));
            if (!canonical || !points.after_definition[instruction.uses[0].id] ||
                !points.after_definition[instruction.uses[1].id]) continue;

            const auto shape = instruction.operands.back();
            const auto bias_value =
                [&](machine::Register source,
                    const Definition& definition) {
                    const auto bias_key =
                        (static_cast<std::uint64_t>(mask.id) << 32U) |
                        source.id;
                    const auto found = biased_values.find(bias_key);
                    if (found != biased_values.end()) {
                        return found->second;
                    }
                    const auto result = create_vector_temporary(
                        source.mode, instruction.location);
                    auto bias = target_instruction(
                        Opcode::Vxor, instruction.location);
                    bias.inline_site = instruction.inline_site;
                    bias.defs.push_back(result);
                    bias.uses = {source, mask};
                    bias.operands = {
                        register_operand(source),
                        register_operand(mask), shape};
                    biased_values.emplace(bias_key, result);
                    // The mask is defined immediately before the entry
                    // terminator. A first vector load can be in this
                    // block too, so its XOR must follow the mask just
                    // like the XOR of an invariant splat.
                    if (definition.block == current_.entry.value) {
                        entry_biases.push_back(std::move(bias));
                    } else {
                        biases_after_definition[points.after_definition[source.id]].push_back(
                            std::move(bias));
                    }
                    return result;
                };
            const auto original_opcode = decode_opcode(
                machine::TargetOpcodeId{
                    static_cast<std::uint32_t>(
                        std::get<machine::ImmediateOperand>(
                            instruction.operands[
                                instruction.operands.size() - 2])
                            .value)});
            const auto biased_left = bias_value(
                instruction.uses[0], left_definition->second);
            const auto biased_right = bias_value(
                instruction.uses[1], right_definition->second);
            instruction.uses[0] = biased_left;
            instruction.uses[1] = biased_right;
            instruction.operands[0] = register_operand(biased_left);
            instruction.operands[3] = register_operand(biased_right);
            auto& encoded = std::get<machine::ImmediateOperand>(
                instruction.operands[
                    instruction.operands.size() - 2]);
            encoded.value = static_cast<std::uint64_t>(
                signed_comparison(original_opcode));
            if (original_opcode == Opcode::VcmpUlt ||
                original_opcode == Opcode::VcmpUgt) {
                instruction.uses.erase(instruction.uses.begin() + 2);
                instruction.operands.erase(
                    instruction.operands.end() - 3);
            }
        }
    }

    insert_after(biases_after_definition);

    auto& entry = current_.blocks[current_.entry.value];
    const auto position = entry.instructions.empty()
        ? entry.instructions.end()
        : std::prev(entry.instructions.end());
    entry.instructions.insert(
        position,
        std::make_move_iterator(materializers.begin()),
        std::make_move_iterator(materializers.end()));
    const auto bias_position = entry.instructions.empty()
        ? entry.instructions.end()
        : std::prev(entry.instructions.end());
    entry.instructions.insert(
        bias_position,
        std::make_move_iterator(entry_biases.begin()),
        std::make_move_iterator(entry_biases.end()));
}

void MachineLowerer::fuse_compare_selects() {
    if (!options_.compare_select_fusion) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        auto& instructions = block.instructions;
        // Unfused selects per condition and the single-definition sites of
        // each virtual register, kept current while this block is fused.
        // Erasure is deferred, so instruction indices stay stable.
        std::unordered_map<std::uint32_t, unsigned> selectable;
        std::unordered_map<std::uint32_t, std::vector<std::size_t>> definitions;
        std::vector<bool> erased(instructions.size());
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.opcode == Opcode::Select &&
                instruction.condition_predicate.empty() &&
                instruction.uses.size() == 3 &&
                instruction.uses.front().kind == machine::RegisterKind::Virtual) {
                ++selectable[instruction.uses.front().id];
            }
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual) {
                definitions[instruction.defs.front().id].push_back(index);
            }
        }
        const auto first_definition = [&](machine::Register reg, std::size_t limit)
            -> std::optional<std::size_t> {
            const auto found = definitions.find(reg.id);
            if (found == definitions.end()) return std::nullopt;
            for (const auto index : found->second) {
                if (index >= limit) break;
                if (!erased[index]) return index;
            }
            return std::nullopt;
        };
        for (std::size_t selection_index = 0;
             selection_index < instructions.size(); ++selection_index) {
            auto& selection = instructions[selection_index];
            if (selection.opcode != Opcode::Select ||
                !selection.condition_predicate.empty() ||
                selection.uses.size() != 3 ||
                selection.uses.front().kind !=
                    machine::RegisterKind::Virtual ||
                selection.uses.front().id >= uses.size()) {
                continue;
            }
            const auto condition = selection.uses.front();
            // A flags target can profitably duplicate a pure comparison
            // into several conditional moves.  Compared with keeping a
            // materialized boolean, this removes SETcc and every TEST of
            // that byte while adding no instructions: N CMP/CMOV pairs
            // replace CMP/SETcc plus N TEST/CMOV pairs.  Require every
            // use to be a selectable consumer in this block so cloning
            // never penalizes a remaining ordinary boolean use.
            const auto selectable_uses = selectable[condition.id];
            if (selectable_uses == 0 ||
                uses[condition.id] != selectable_uses) {
                continue;
            }
            const auto definition_index =
                first_definition(condition, selection_index);
            if (!definition_index) continue;
            const auto& definition = instructions[*definition_index];
            if (definition.kind != machine::InstructionKind::Target ||
                definition.uses.empty() ||
                definition.uses.front().mode.bits > 64 ||
                definition.operands.empty() || definition.patch ||
                definition.has_side_effects || definition.may_load ||
                definition.may_store) {
                continue;
            }
            const auto base = binary_base_opcode(definition.opcode);
            const bool comparison =
                has_property(base, OpcodeProperty::Comparison) &&
                !has_property(base, OpcodeProperty::Floating) &&
                !has_property(base, OpcodeProperty::Vector);
            const bool iszero = definition.opcode == Opcode::Iszero;
            const bool mask_test = definition.opcode == Opcode::TestEqImm ||
                                   definition.opcode == Opcode::TestNeImm;
            if (!comparison && !iszero && !mask_test) continue;

            const auto truth = selection.uses[1];
            const auto falsity = selection.uses[2];
            const auto truth_operand = selection.operands[1];
            const auto falsity_operand = selection.operands[2];
            if (uses[condition.id] == 1 &&
                (base == Opcode::CmpEq || base == Opcode::CmpNe) &&
                has_property(definition.opcode,
                             OpcodeProperty::Immediate) &&
                definition.uses.size() == 1 &&
                definition.operands.size() >= 2) {
                const auto* zero =
                    std::get_if<machine::ImmediateOperand>(
                        &definition.operands.back());
                const auto masked = definition.uses.front();
                const auto mask_index =
                    masked.kind == machine::RegisterKind::Virtual
                        ? first_definition(masked, *definition_index)
                        : std::nullopt;
                if (zero && zero->value == 0 && zero->high == 0 &&
                    mask_index && uses[masked.id] == 1 &&
                    instructions[*mask_index].opcode == Opcode::AndImm &&
                    instructions[*mask_index].uses.size() == 1 &&
                    instructions[*mask_index].operands.size() >= 2 &&
                    !instructions[*mask_index].patch &&
                    !instructions[*mask_index].has_side_effects) {
                    const auto& mask_definition = instructions[*mask_index];
                    selection.condition_predicate =
                        base == Opcode::CmpEq
                            ? Opcode::TestEqImm
                            : Opcode::TestNeImm;
                    selection.uses = mask_definition.uses;
                    selection.uses.push_back(truth);
                    selection.uses.push_back(falsity);
                    selection.operands = {
                        mask_definition.operands.front(),
                        mask_definition.operands.back(),
                        truth_operand, falsity_operand};
                    --selectable[condition.id];
                    erased[*definition_index] = true;
                    erased[*mask_index] = true;
                    continue;
                }
            }
            selection.condition_predicate = iszero
                ? machine::TargetOpcodeId{Opcode::CmpEqImm}
                : definition.opcode;
            selection.uses = definition.uses;
            selection.uses.push_back(truth);
            selection.uses.push_back(falsity);
            selection.operands = definition.operands;
            if (iszero) {
                selection.operands.push_back(
                    machine::ImmediateOperand{
                        0, 0, definition.uses.front().mode, false});
            }
            selection.operands.push_back(truth_operand);
            selection.operands.push_back(falsity_operand);
            --selectable[condition.id];
            --uses[condition.id];
            for (const auto use : definition.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
            if (uses[condition.id] == 0) {
                for (const auto use : definition.uses) {
                    if (use.kind == machine::RegisterKind::Virtual &&
                        use.id < uses.size()) {
                        --uses[use.id];
                    }
                }
                erased[*definition_index] = true;
            }
        }
        if (std::find(erased.begin(), erased.end(), true) == erased.end()) continue;
        std::vector<machine::Instruction> kept;
        kept.reserve(instructions.size());
        for (std::size_t index = 0; index < instructions.size(); ++index)
            if (!erased[index]) kept.push_back(std::move(instructions[index]));
        instructions = std::move(kept);
    }
    fold_truncated_clamps(uses);
}

// A clamp viewed through its low k bits needs only a sign mask
// outside [0, 2^k - 1]. Leave the full-width selects intact if
// another consumer needs them.
void MachineLowerer::fold_truncated_clamps(std::span<const unsigned> uses) {
    if (!options_.machine_combine || !options_.machine_dce ||
        options_.optimize_for != OptimizationGoal::Speed) return;
    using Reg = machine::Register;
    using Op = machine::Instruction;
    std::vector<const Op*> definitions(uses.size());
    for (const auto& block : current_.blocks)
        for (const auto& op : block.instructions)
            if (op.defs.size() == 1 && op.defs[0].kind == machine::RegisterKind::Virtual)
                definitions[op.defs[0].id] = &op;
    const auto definition = [&](Reg reg) -> const Op* {
        return reg.kind == machine::RegisterKind::Virtual && reg.id < definitions.size()
            ? definitions[reg.id] : nullptr;
    };
    const auto constant = [&](Reg reg, std::uint64_t value) {
        const auto* op = definition(reg);
        if (!op || op->opcode != Opcode::Constant || op->patch || op->operands.size() != 1)
            return false;
        const auto* literal = std::get_if<machine::ImmediateOperand>(&op->operands[0]);
        return literal && !literal->high && literal->value == value;
    };
    struct Clamp {
        Reg result;
        std::uint64_t limit;
    };
    std::unordered_map<const Op*, Clamp> clamps;
    std::unordered_map<std::uint32_t, Reg> byte_clamps;
    for (auto& block : current_.blocks) {
        for (auto& trunc : block.instructions) {
            if (trunc.opcode != Opcode::Trunc || trunc.uses.size() != 1 || trunc.defs.size() != 1)
                continue;
            const unsigned bits = trunc.uses[0].mode.bits;
            const auto k = trunc.defs[0].mode.bits;
            if ((bits != 32 && bits != 64) || !k || k >= 32) continue;
            const auto limit = (std::uint64_t{1} << k) - 1;
            const auto select = [&](Reg reg) -> const Op* {
                const auto* op = definition(reg);
                if (!op || op->opcode != Opcode::Select || uses[reg.id] != 1 ||
                    op->uses.size() != 3 || op->operands.size() != 4 ||
                    !speculatable_guard_instruction(*op) || reg.mode.bits != bits ||
                    op->uses[0].mode != reg.mode) return nullptr;
                return op;
            };
            const auto* outer = select(trunc.uses[0]);
            if (!outer) continue;
            const auto x = outer->uses[0];
            if (x.kind != machine::RegisterKind::Virtual) continue;

            // Partition x into negative, in-range and high. Each
            // accepted predicate is constant on each whole interval.
            const auto arm = [&](const Op& op, int interval) -> unsigned {
                const auto* bound = std::get_if<machine::ImmediateOperand>(&op.operands[1]);
                if (!bound || bound->high || op.uses[0] != x) return 0;
                const auto n = bound->value;
                const auto cmp = op.condition_predicate;
                if (n == 0 && (cmp == Opcode::CmpSltImm || cmp == Opcode::CmpSgeImm))
                    return (interval < 0) == (cmp == Opcode::CmpSltImm) ? 1 : 2;
                if ((n == limit && (cmp == Opcode::CmpSgtImm || cmp == Opcode::CmpSleImm)) ||
                    (n == limit + 1 && (cmp == Opcode::CmpSgeImm || cmp == Opcode::CmpSltImm)))
                    return (interval > 0) == (cmp == Opcode::CmpSgtImm || cmp == Opcode::CmpSgeImm) ? 1 : 2;
                if ((n == limit && (cmp == Opcode::CmpUgtImm || cmp == Opcode::CmpUleImm)) ||
                    (n == limit + 1 && (cmp == Opcode::CmpUgeImm || cmp == Opcode::CmpUltImm)))
                    return (interval != 0) == (cmp == Opcode::CmpUgtImm || cmp == Opcode::CmpUgeImm) ? 1 : 2;
                return 0;
            };
            const auto matches = [&](int interval) {
                const auto a = arm(*outer, interval);
                if (!a) return false;
                auto leaf = outer->uses[a];
                if (const auto* inner = select(leaf); inner && leaf != x) {
                    const auto b = arm(*inner, interval);
                    if (!b) return false;
                    leaf = inner->uses[b];
                }
                return interval == 0 ? leaf == x : constant(leaf, interval < 0 ? 0 : limit);
            };
            if (!matches(-1) || !matches(0) || !matches(1)) continue;
            const bool wide = bits == 64;
            const auto cmov = select_instructions(subtarget_, {bits});
            if (cmov.empty() ||
                subtarget_.latency(wide ? Instruction::Shrq : Instruction::Shrl) +
                subtarget_.latency(wide ? Instruction::Subq : Instruction::Subl) >
                subtarget_.latency(wide ? Instruction::Cmpq : Instruction::Cmpl) +
                subtarget_.latency(cmov.front())) continue;

            const auto result = integer_temporary(x.mode, outer->location);
            clamps.emplace(outer, Clamp{result, limit});
            const auto byte = trunc.defs.front();
            if (bits == 32 && k == 8 && byte.kind == machine::RegisterKind::Virtual &&
                uses[byte.id] == 1 && speculatable_guard_instruction(trunc))
                byte_clamps.emplace(byte.id, x);
            trunc.uses[0] = result;
            trunc.operands[0] = register_operand(result);
        }
    }
    if (clamps.empty()) return;
    std::unordered_map<const Op*, std::optional<Op>> stores;
    if (options_.vector_combine && options_.combine_addresses && byte_clamps.size() >= 3)
        pack_clamped_bytes(byte_clamps, definitions, stores);
    // Keep the replacement at the select. The truncation may be
    // across a call, a store or even a loop boundary.
    for (auto& block : current_.blocks) {
        if (std::ranges::none_of(block.instructions, [&](const Op& op) {
                return clamps.contains(&op) || stores.contains(&op);
            })) continue;
        std::vector<Op> code;
        for (auto& op : block.instructions) {
            if (const auto store = stores.find(&op); store != stores.end()) {
                if (store->second) {
                    code.push_back(std::move(*store->second));
                    code.push_back(std::move(op));
                }
                continue;
            }
            const auto found = clamps.find(&op);
            if (found == clamps.end()) {
                code.push_back(std::move(op));
                continue;
            }
            const auto [result, limit] = found->second;
            const auto x = op.uses[0];
            // (unsigned(x) >> (bits-1)) - 1 is zero or all ones.
            const auto sign = integer_temporary(x.mode, op.location);
            const auto mask = integer_temporary(x.mode, op.location);
            const auto emit = [&](Opcode opcode, Reg dst, Reg src, std::uint64_t n) {
                auto step = target_instruction(opcode, op.location);
                step.inline_site = op.inline_site;
                step.take_debug_place(op);
                step.defs = {dst};
                step.uses = {src};
                step.operands = {register_operand(src), immediate_operand(n, 0, x.mode)};
                code.push_back(std::move(step));
            };
            emit(Opcode::ShrUImm, sign, x, x.mode.bits - 1U);
            emit(Opcode::SubImm, mask, sign, 1);
            op.condition_predicate = Opcode::CmpUgtImm;
            op.defs = {result};
            op.uses = {x, mask, x};
            op.operands = {register_operand(x), immediate_operand(limit, 0, x.mode),
                           register_operand(mask), register_operand(x)};
            code.push_back(std::move(op));
        }
        block.instructions = std::move(code);
    }
}

// Replace four consecutive byte writes by one unaligned dword write.
// Three or more clamps pay for assembling the SSE2 input and narrowing it.
void MachineLowerer::pack_clamped_bytes(
    const std::unordered_map<std::uint32_t, machine::Register>& inputs,
    std::span<const machine::Instruction* const> definitions,
    std::unordered_map<const machine::Instruction*, std::optional<machine::Instruction>>& stores) {
    using Reg = machine::Register;
    using Op = machine::Instruction;
    // Avoid changing the grouping of writes around a volatile store.
    if (std::ranges::any_of(source_->values, [](const auto& value) {
            return value.kind == mir::ValueKind::PointerStore && value.is_volatile_access;
        })) return;
    const auto* abi = abi_model(current_.abi);
    for (const auto name : {"rax", "xmm0", "xmm1", "xmm2"}) {
        if (!current_function_may_clobber(*find_register_view(name)) ||
            (abi && register_reserved(subtarget_.target(), options_, *abi, name))) return;
    }
    const auto definition = [&](Reg value) -> const Op* {
        return value.kind == machine::RegisterKind::Virtual && value.id < definitions.size()
            ? definitions[value.id] : nullptr;
    };
    const auto literal = [&](Reg value) -> const machine::ImmediateOperand* {
        const auto* op = definition(value);
        if (!op || op->opcode != Opcode::Constant || op->patch || op->operands.size() != 1)
            return nullptr;
        return std::get_if<machine::ImmediateOperand>(&op->operands.front());
    };
    const auto address = [&](Reg pointer) -> std::pair<Reg, std::uint64_t> {
        const auto* op = definition(pointer);
        if (op && op->opcode == Opcode::IndexedAddress && !op->patch &&
            op->uses.size() == 2 && op->operands.size() == 3 &&
            op->uses[0].mode == machine::i64 && op->uses[1].mode == machine::i64) {
            const auto* scale = std::get_if<machine::ImmediateOperand>(&op->operands[2]);
            const auto* index = literal(op->uses[1]);
            if (scale && scale->value == 1 && index) return {op->uses[0], index->value};
        }
        return {pointer, 0};
    };
    for (auto& block : current_.blocks) {
        std::array<Op*, 4> group{};
        unsigned count = 0;
        for (auto& op : block.instructions) {
            if (speculatable_guard_instruction(op)) continue;
            if (op.opcode != Opcode::PointerStore || op.patch || op.may_trap ||
                op.uses.size() != 2 || op.operands.size() != 2 ||
                op.uses[0].mode != machine::i64 || op.uses[1].mode != machine::i8 ||
                op.uses[1].kind != machine::RegisterKind::Virtual ||
                (!inputs.contains(op.uses[1].id) && !literal(op.uses[1]))) {
                count = 0;
                continue;
            }
            if (count) {
                const auto [base, offset] = address(group[0]->uses[0]);
                const auto [next, index] = address(op.uses[0]);
                if (base != next || index != offset + count) count = 0;
            }
            group[count++] = &op;
            if (count != group.size()) continue;
            count = 0;
            auto pack = target_instruction(Opcode::PackClampedBytes, op.location);
            for (const auto* store : group) {
                const auto byte = store->uses[1];
                if (const auto found = inputs.find(byte.id); found != inputs.end()) {
                    pack.uses.push_back(found->second);
                    pack.operands.push_back(register_operand(found->second));
                } else {
                    const auto n = literal(byte)->value & 255U;
                    pack.operands.push_back(immediate_operand(n, 0, machine::i32));
                }
            }
            if (pack.uses.size() < 3) continue;
            const auto result = integer_temporary(machine::i32, op.location);
            pack.inline_site = op.inline_site;
            pack.take_debug_place(op);
            pack.defs = {result};
            append_fixed_clobber(pack, "rax", machine::i64);
            for (const auto name : {"xmm0", "xmm1", "xmm2"})
                append_fixed_clobber(pack, name, machine::i128);
            for (unsigned i = 0; i < 3; ++i) stores.emplace(group[i], std::nullopt);
            stores.emplace(&op, std::move(pack));
            op.uses = {group[0]->uses[0], result};
            op.operands = {register_operand(op.uses[0]), register_operand(result)};
            op.memory.reset();
        }
    }
}

// A floating select whose boolean comes from a comparison of values as
// wide as the selected ones in its block forms its mask from that
// comparison (CMPSS/CMPSD instead of COMISS and SETcc). The comparison
// is duplicated into several selects only when it cannot trap.
// A select between two floating constants on a boolean takes them as
// immediates where select_instructions prefers selecting their bit
// patterns in a general register, so neither constant needs a register
// or a load.
void MachineLowerer::fold_float_select_constants() {
    if (!options_.machine_combine) return;
    const auto count = current_.virtual_registers.size();
    std::vector<std::optional<machine::ImmediateOperand>> constants(count);
    std::vector<const machine::Instruction*> definitions(count);
    std::vector<unsigned> uses(count);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.defs.size() == 1 && instruction.defs.front().kind == machine::RegisterKind::Virtual)
                definitions[instruction.defs.front().id] = &instruction;
            if (instruction.opcode == Opcode::Fconstant &&
                instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.operands.size() == 1) {
                if (const auto* immediate =
                        std::get_if<machine::ImmediateOperand>(
                            &instruction.operands.front())) {
                    constants[instruction.defs.front().id] = *immediate;
                }
            }
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                }
            }
        }
    }
    const auto constant = [&](machine::Register value)
        -> const machine::ImmediateOperand* {
        return value.kind == machine::RegisterKind::Virtual &&
                       value.id < count && constants[value.id]
            ? &*constants[value.id] : nullptr;
    };
    bool folded = false;
    for (auto& block : current_.blocks) {
        for (auto& instruction : block.instructions) {
            if (instruction.opcode != Opcode::Fselect ||
                !instruction.condition_predicate.empty() ||
                instruction.uses.size() != 3 ||
                instruction.defs.size() != 1) {
                continue;
            }
            const auto* truth = constant(instruction.uses[1]);
            const auto* falsity = constant(instruction.uses[2]);
            if (!truth || !falsity) continue;
            const auto bits = instruction.defs.front().mode.bits;
            auto condition = instruction.uses.front();
            unsigned table_scale{};
            auto double_form = DoubleConstantSelect::Blend;
            if (bits == 32) {
                const auto plan =
                    select_instructions(subtarget_, {32, true, false, true});
                if (std::find(plan.begin(), plan.end(),
                              InstructionCostId{Instruction::Xorl}) == plan.end())
                    continue;
            } else if (bits == 64 && uses[instruction.uses[1].id] == 1 &&
                       uses[instruction.uses[2].id] == 1) {
                double_form = double_constant_select(
                    subtarget_, options_, truth->value, falsity->value);
            } else {
                continue;
            }
            const auto* test = condition.kind == machine::RegisterKind::Virtual
                ? definitions[condition.id] : nullptr;
            const bool indexable = bits == 64 ? double_form == DoubleConstantSelect::ConditionalMove
                : test && uses[condition.id] == 1 && uses[instruction.uses[1].id] == 1 &&
                  uses[instruction.uses[2].id] == 1 && !std::has_single_bit(truth->value ^ falsity->value);
            if (test && indexable && double_literal_pool(options_) &&
                options_.machine_dce && options_.optimize_for == OptimizationGoal::Speed &&
                (test->opcode == Opcode::CmpNeImm || test->opcode == Opcode::CmpEqImm) &&
                test->uses.size() == 1 && test->operands.size() == 2 &&
                std::get<machine::ImmediateOperand>(test->operands[1]).value == 0) {
                const auto input = test->uses.front();
                const auto* masked = input.kind == machine::RegisterKind::Virtual
                    ? definitions[input.id] : nullptr;
                if (masked && masked->opcode == Opcode::AndImm && input.mode.bits == 64 &&
                    masked->operands.size() == 2) {
                    const auto bit = std::get<machine::ImmediateOperand>(masked->operands[1]).value;
                    if (bit <= bits / 8 && std::has_single_bit(bit)) {
                        table_scale = static_cast<unsigned>(bits / 8 / bit);
                        double_form = DoubleConstantSelect::Indexed;
                        condition = input;
                        if (test->opcode == Opcode::CmpEqImm) std::swap(truth, falsity);
                    }
                }
            }
            if (bits == 64 && double_form == DoubleConstantSelect::Blend) continue;
            --uses[instruction.uses[1].id];
            --uses[instruction.uses[2].id];
            instruction.operands = {register_operand(condition), *truth, *falsity};
            instruction.uses = {condition};
            if (bits == 64 || table_scale) {
                instruction.operands.push_back(immediate_operand(
                    static_cast<unsigned>(double_form), 0, machine::i8));
                if (table_scale)
                    instruction.operands.push_back(immediate_operand(table_scale, 0, machine::i64));
                append_fixed_clobber(instruction, "rdx", machine::i64);
            }
            // RAX forms the result, which a home receives through XMM0.
            std::erase_if(instruction.clobbers,
                          [&](const machine::Register& clobber) {
                              const auto* view = canonical_storage_view(
                                  machine::PhysicalRegisterId{clobber.id});
                              return view && view->name != "rax" &&
                                     view->name != "xmm0" &&
                                     !((bits == 64 || table_scale) && view->name == "rdx");
                          });
            folded = true;
        }
    }
    if (!folded) return;
    for (auto& block : current_.blocks) {
        std::erase_if(
            block.instructions,
            [&](const machine::Instruction& instruction) {
                return instruction.opcode == Opcode::Fconstant &&
                       instruction.defs.size() == 1 &&
                       instruction.defs.front().kind ==
                           machine::RegisterKind::Virtual &&
                       instruction.defs.front().id < count &&
                       uses[instruction.defs.front().id] == 0;
            });
    }
}

// MIN/MAX returns its second input for both ties and unordered
// comparisons. The false arm must occupy that position even when
// the comparison reads the inputs in the opposite order. This is
// different from the language's fmin and fmax intrinsics.
std::optional<bool> MachineLowerer::select_minimum(const machine::Instruction& compare,
                                          const machine::Instruction& select) {
    if (compare.may_trap || compare.has_side_effects || compare.patch || select.patch) return {};
    const auto op = compare.opcode;
    const bool less = op == Opcode::FcmpLt || op == Opcode::VcmpSlt;
    if (!less && op != Opcode::FcmpGt && op != Opcode::VcmpSgt) return {};
    if (select.uses[1] == compare.uses[0] && select.uses[2] == compare.uses[1]) return less;
    if (select.uses[1] == compare.uses[1] && select.uses[2] == compare.uses[0]) return !less;
    return {};
}

void MachineLowerer::fuse_compare_float_selects() {
    if (!options_.compare_select_fusion) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    std::vector<bool> zeros(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Fconstant && !instruction.patch &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual) {
                const auto* literal = std::get_if<machine::ImmediateOperand>(&instruction.operands.front());
                const auto bits = instruction.defs.front().mode.bits;
                zeros[instruction.defs.front().id] = literal && !literal->high && (bits == 32 || bits == 64) &&
                    !(literal->value & ~(std::uint64_t{1} << (bits - 1U)));
            }
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        auto& instructions = block.instructions;
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        std::unordered_map<std::uint32_t, unsigned> selects;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& instruction = instructions[index];
            if (instruction.opcode == Opcode::Fselect &&
                instruction.condition_predicate.empty() &&
                instruction.uses.size() == 3 &&
                instruction.uses.front().kind ==
                    machine::RegisterKind::Virtual) {
                ++selects[instruction.uses.front().id];
            }
            if (instruction.defs.size() == 1 &&
                instruction.defs.front().kind ==
                    machine::RegisterKind::Virtual) {
                definitions.emplace(instruction.defs.front().id, index);
            }
        }
        std::vector<bool> erased(instructions.size());
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            auto& selection = instructions[index];
            if (selection.opcode != Opcode::Fselect ||
                !selection.condition_predicate.empty() ||
                selection.uses.size() != 3 ||
                selection.uses.front().kind !=
                    machine::RegisterKind::Virtual ||
                selection.uses.front().id >= uses.size()) {
                continue;
            }
            const auto condition = selection.uses.front();
            const auto found = definitions.find(condition.id);
            if (found == definitions.end() || found->second >= index ||
                erased[found->second]) {
                continue;
            }
            const auto& comparison = instructions[found->second];
            const auto opcode = comparison.opcode;
            const bool scalar_comparison =
                opcode == Opcode::FcmpEq || opcode == Opcode::FcmpNe ||
                opcode == Opcode::FcmpLt || opcode == Opcode::FcmpLe ||
                opcode == Opcode::FcmpGt || opcode == Opcode::FcmpGe;
            if (!scalar_comparison || comparison.uses.size() != 2 ||
                comparison.uses.front().mode.bits !=
                    selection.defs.front().mode.bits ||
                comparison.patch ||
                selects[condition.id] != uses[condition.id] ||
                (uses[condition.id] > 1 &&
                 comparison.has_side_effects)) {
                continue;
            }
            const auto truth = selection.uses[1];
            const auto falsity = selection.uses[2];
            // x < 0 where x < -x: an absolute value is the greater one of
            // x and -x, and its negation the lesser one.
            const auto absolute = [&]() -> std::optional<bool> {
                if ((opcode != Opcode::FcmpLt && opcode != Opcode::FcmpGt) || comparison.may_trap ||
                    comparison.has_side_effects || selection.patch ||
                    std::ranges::any_of(comparison.uses, [](const machine::Register& use) {
                        return use.kind != machine::RegisterKind::Virtual;
                    })) return {};
                const bool swapped = zeros[comparison.uses[0].id];
                if (!swapped && !zeros[comparison.uses[1].id]) return {};
                const auto x = comparison.uses[swapped];
                const auto negated = truth == x ? falsity : falsity == x ? truth : machine::Register{};
                const auto definition = definitions.find(negated.id);
                if (negated.kind != machine::RegisterKind::Virtual || definition == definitions.end() ||
                    instructions[definition->second].opcode != Opcode::Fneg ||
                    instructions[definition->second].uses.front() != x) return {};
                const bool negative = (opcode == Opcode::FcmpLt) != swapped;
                return (truth == x) == negative;
            };
            auto minimum = select_minimum(comparison, selection);
            if (!minimum) minimum = absolute();
            if (minimum && (truth.mode.bits == 32 || truth.mode.bits == 64)) {
                selection.opcode = *minimum ? Opcode::FselectMin : Opcode::FselectMax;
                selection.uses = {truth, falsity};
                selection.operands = {register_operand(truth), register_operand(falsity)};
                selection.clobbers.clear();
                if (--uses[condition.id] == 0) erased[found->second] = true;
                continue;
            }
            selection.condition_predicate = opcode;
            selection.uses = comparison.uses;
            selection.uses.push_back(truth);
            selection.uses.push_back(falsity);
            selection.operands.clear();
            for (const auto use : selection.uses) {
                selection.operands.push_back(register_operand(use));
            }
            // The comparison's mask needs no boolean scratch.
            std::erase_if(selection.clobbers,
                          [&](const machine::Register& clobber) {
                              const auto* view =
                                  canonical_storage_view(
                                      machine::PhysicalRegisterId{
                                          clobber.id});
                              return view &&
                                     view->register_class ==
                                         RegisterClass::integer;
                          });
            for (const auto use : comparison.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
            if (--uses[condition.id] == 0) {
                for (const auto use : comparison.uses) {
                    if (use.kind == machine::RegisterKind::Virtual &&
                        use.id < uses.size()) {
                        --uses[use.id];
                    }
                }
                erased[found->second] = true;
            }
        }
        if (std::find(erased.begin(), erased.end(), true) == erased.end()) {
            continue;
        }
        std::vector<machine::Instruction> kept;
        kept.reserve(instructions.size());
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            if (!erased[index]) kept.push_back(std::move(instructions[index]));
        }
        instructions = std::move(kept);
    }
}

void MachineLowerer::fold_inverted_masks() {
    if (!options_.machine_combine) return;
    const auto count = current_.virtual_registers.size();
    std::vector<machine::Instruction*> comparisons(count);
    std::vector<unsigned> reads(count);
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if ((packed_vector_compare_predicate(op.opcode) || op.opcode == Opcode::Vnot) &&
                op.defs.size() == 1) comparisons[op.defs.front().id] = &op;
            for (const auto use : op.uses)
                if (use.kind == machine::RegisterKind::Virtual) ++reads[use.id];
        }
    }
    std::vector<bool> inverted(count), folded(count);

    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.opcode != Opcode::Vand || op.uses.size() != 2) continue;
            for (unsigned i = 0; i < 2; ++i) {
                const auto mask = op.uses[i];
                if (mask.kind != machine::RegisterKind::Virtual || reads[mask.id] != 1) continue;
                auto* compare = comparisons[mask.id];
                if (!compare) continue;
                const auto shape = vector_shape(*compare);
                const auto width = mask.mode.bits;
                if (compare->opcode == Opcode::Vnot && (width == 128 ||
                    (width == 256 && subtarget_.has_feature(Feature::Avx2)))) {
                    op.opcode = Opcode::VandNot;
                    op.uses = {compare->uses.front(), op.uses[1 - i]};
                    op.operands[0] = register_operand(op.uses.front());
                    op.operands[1] = register_operand(op.uses.back());
                    folded[mask.id] = inverted[mask.id] = true;
                    break;
                }
                if (shape.floating || (width != 128 && width != 256) ||
                    width > preferred_vector_width(options_) ||
                    !packed_integer_operation_supported(subtarget_, compare->opcode,
                                                        shape.element_bits, width, false)) continue;
                // These integer predicates otherwise invert a packed
                // equality or greater-than result with an all-ones mask.
                switch (decode_opcode(compare->opcode)) {
                case Opcode::VcmpNe:  compare->opcode = Opcode::VcmpEq; break;
                case Opcode::VcmpSle: compare->opcode = Opcode::VcmpSgt; break;
                case Opcode::VcmpSge: compare->opcode = Opcode::VcmpSlt; break;
                case Opcode::VcmpUle: compare->opcode = Opcode::VcmpUgt; break;
                case Opcode::VcmpUge: compare->opcode = Opcode::VcmpUlt; break;
                default: continue;
                }
                inverted[mask.id] = true;
                op.opcode = Opcode::VandNot;
                if (i == 1) {
                    std::swap(op.uses[0], op.uses[1]);
                    std::swap(op.operands[0], op.operands[1]);
                }
                break;
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(block.instructions, [&](const auto& op) {
            return op.opcode == Opcode::Vnot && folded[op.defs.front().id];
        });
    }
    native::discard_debug_values(current_, inverted);
}

void MachineLowerer::fuse_vector_selects() {
    if (!options_.compare_select_fusion) return;
    const auto count = current_.virtual_registers.size();
    using Definition = std::pair<std::uint32_t, std::size_t>;
    std::vector<std::optional<Definition>> definitions(count);
    std::vector<unsigned> uses(count);
    for (const auto& block : current_.blocks) {
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            const auto& instruction = block.instructions[index];
            for (const auto reg : instruction.defs) {
                if (reg.kind == machine::RegisterKind::Virtual &&
                    reg.id < count) {
                    definitions[reg.id] = {block.id.value, index};
                }
            }
            for (const auto reg : instruction.uses) {
                if (reg.kind == machine::RegisterKind::Virtual &&
                    reg.id < count) {
                    ++uses[reg.id];
                }
            }
        }
    }
    const auto definition = [&](machine::Register reg)
        -> const machine::Instruction* {
        if (reg.kind != machine::RegisterKind::Virtual ||
            reg.id >= definitions.size() || !definitions[reg.id]) {
            return nullptr;
        }
        const auto [block, index] = *definitions[reg.id];
        return &current_.blocks[block].instructions[index];
    };
    const auto vector_constant = [&](machine::Register reg)
        -> std::optional<std::uint64_t> {
        const auto* splat = definition(reg);
        if (!splat) return std::nullopt;
        const machine::ImmediateOperand* immediate = nullptr;
        if (splat->opcode == Opcode::VsplatConstant &&
            !splat->operands.empty()) {
            immediate = std::get_if<machine::ImmediateOperand>(
                &splat->operands.front());
        } else if (splat->opcode == Opcode::Vsplat &&
                   splat->uses.size() == 1) {
            const auto* scalar = definition(splat->uses.front());
            if (scalar && scalar->opcode == Opcode::Constant &&
                !scalar->operands.empty()) {
                immediate = std::get_if<machine::ImmediateOperand>(
                    &scalar->operands.front());
            }
        }
        if (!immediate || immediate->high != 0) return std::nullopt;
        return immediate->value;
    };

    std::unordered_set<std::uint32_t> removed_definitions;
    for (auto& block : current_.blocks) {
        for (auto& select : block.instructions) {
            if (select.opcode != Opcode::Vselect ||
                select.uses.size() != 3 ||
                select.uses.front().kind !=
                    machine::RegisterKind::Virtual ||
                select.uses.front().id >= uses.size() ||
                uses[select.uses.front().id] != 1) {
                continue;
            }
            const auto condition = select.uses.front();
            const auto* compare = definition(condition);
            if (!compare || compare->uses.size() != 2 ||
                compare->defs.size() != 1) {
                continue;
            }
            const machine::ImmediateOperand* shape = nullptr;
            for (auto operand = select.operands.rbegin();
                 operand != select.operands.rend(); ++operand) {
                if ((shape = std::get_if<machine::ImmediateOperand>(
                         &*operand))) {
                    break;
                }
            }
            if (!shape) continue;
            if (vector_shape(select).floating) {
                const auto minimum = select_minimum(*compare, select);
                const auto width = select.defs.front().mode.bits;
                const auto lanes = vector_shape(*compare);
                if (!minimum || !lanes.floating || lanes.element_bits != shape->value ||
                    (shape->value != 32 && shape->value != 64) ||
                    !(width == 128 || (width == 256 && subtarget_.has_feature(Feature::Avx)) ||
                      (width == 512 && subtarget_.has_feature(Feature::Avx512f)))) continue;
                const auto metadata = *shape;
                const auto truth = select.uses[1], falsity = select.uses[2];
                select.opcode = Opcode::Vextremum;
                select.uses = {truth, falsity};
                select.operands = {register_operand(truth), register_operand(falsity),
                    immediate_operand(*minimum ? 0 : 1, 0, machine::i8), metadata};
                select.clobbers.clear();
                removed_definitions.insert(condition.id);
                continue;
            }
            const auto bits = shape->value;
            const auto truth = select.uses[1];
            const auto falsity = select.uses[2];
            const auto left = compare->uses[0];
            const auto right = compare->uses[1];
            const bool direct = truth == left && falsity == right;
            const bool exchanged = truth == right && falsity == left;
            const bool less = compare->opcode == Opcode::VcmpSlt ||
                compare->opcode == Opcode::VcmpSle ||
                compare->opcode == Opcode::VcmpUlt ||
                compare->opcode == Opcode::VcmpUle;
            const bool greater = compare->opcode == Opcode::VcmpSgt ||
                compare->opcode == Opcode::VcmpSge ||
                compare->opcode == Opcode::VcmpUgt ||
                compare->opcode == Opcode::VcmpUge;
            const bool signed_order = compare->opcode == Opcode::VcmpSlt ||
                compare->opcode == Opcode::VcmpSle ||
                compare->opcode == Opcode::VcmpSgt ||
                compare->opcode == Opcode::VcmpSge;
            const auto width = select.defs.front().mode.bits;
            if ((direct || exchanged) && (less || greater) &&
                (bits == 8 || bits == 16 || bits == 32) &&
                ((width == 128 &&
                  (subtarget_.has_feature(Feature::Sse41) ||
                   (bits == 16 || (!signed_order && bits == 8)))) ||
                 (width == 256 && subtarget_.has_feature(Feature::Avx2)))) {
                const auto metadata = *shape;
                const bool minimum = less == direct;
                select.opcode = Opcode::Vextremum;
                select.uses = {left, right};
                select.operands = {register_operand(left), register_operand(right),
                    immediate_operand((signed_order ? 2U : 0U) | (minimum ? 0U : 1U),
                                      0, machine::i8), metadata};
                select.clobbers.clear();
                if (!signed_order && bits == 16 && !subtarget_.has_feature(Feature::Sse41))
                    append_fixed_clobber(select, "xmm2", machine::i128);
                removed_definitions.insert(condition.id);
                continue;
            }
            if (!subtarget_.has_feature(Feature::Avx) || (bits != 32 && bits != 64)) continue;
            const auto rhs = vector_constant(compare->uses[1]);
            bool true_when_sign{};
            bool matched{};
            if ((compare->opcode == Opcode::VcmpUlt ||
                 compare->opcode == Opcode::VcmpUge) &&
                rhs && *rhs == (1ULL << (shape->value - 1U))) {
                true_when_sign = compare->opcode == Opcode::VcmpUge;
                matched = true;
            } else if ((compare->opcode == Opcode::VcmpSlt ||
                        compare->opcode == Opcode::VcmpSge) &&
                       rhs && *rhs == 0) {
                true_when_sign = compare->opcode == Opcode::VcmpSlt;
                matched = true;
            }
            if (!matched) continue;

            select.opcode = Opcode::VselectSign;
            select.uses.front() = compare->uses.front();
            if (!select.operands.empty()) {
                select.operands.front() =
                    register_operand(compare->uses.front());
                select.operands.insert(
                    std::prev(select.operands.end()),
                    immediate_operand(true_when_sign ? 1U : 0U, 0,
                                      machine::i8));
            }
            removed_definitions.insert(condition.id);
        }
    }
    if (removed_definitions.empty()) return;
    for (auto& block : current_.blocks) {
        std::erase_if(
            block.instructions,
            [&](const machine::Instruction& instruction) {
                return instruction.defs.size() == 1 &&
                       instruction.defs.front().kind ==
                           machine::RegisterKind::Virtual &&
                       removed_definitions.contains(
                           instruction.defs.front().id);
            });
    }
    std::fill(uses.begin(), uses.end(), 0U);
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto reg : instruction.uses) {
                if (reg.kind == machine::RegisterKind::Virtual &&
                    reg.id < uses.size()) {
                    ++uses[reg.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(
            block.instructions,
            [&](const machine::Instruction& instruction) {
                return (instruction.opcode == Opcode::Vsplat ||
                        instruction.opcode == Opcode::VsplatConstant) &&
                       instruction.defs.size() == 1 &&
                       instruction.defs.front().kind ==
                           machine::RegisterKind::Virtual &&
                       instruction.defs.front().id < uses.size() &&
                       uses[instruction.defs.front().id] == 0;
            });
    }
}

// `x == 0 ? c : x - 1` and its inverse select by the borrow of the
// decrement, which computes the other arm: SUB $1 and CMOVB/CMOVAE
// instead of LEA, CMP, and CMOV.
void MachineLowerer::fuse_borrow_selects() {
    if (!options_.compare_select_fusion) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& select = block.instructions[index];
            const bool equal = select.condition_predicate == Opcode::CmpEqImm;
            const auto* zero = select.operands.size() == 4
                ? std::get_if<machine::ImmediateOperand>(&select.operands[1])
                : nullptr;
            if (select.opcode == Opcode::Select &&
                (equal || select.condition_predicate == Opcode::CmpNeImm) &&
                select.defs.size() == 1 && select.uses.size() == 3 &&
                zero && zero->value == 0 && zero->high == 0 &&
                (select.defs.front().mode.bits == 32 ||
                 select.defs.front().mode.bits == 64)) {
                const auto tested = select.uses[0];
                const auto bits = select.defs.front().mode.bits;
                const auto all_ones =
                    bits == 64 ? ~std::uint64_t{0} : 0xffffffffULL;
                for (const unsigned arm : {1U, 2U}) {
                    const auto value = select.uses[arm];
                    if (value.kind != machine::RegisterKind::Virtual ||
                        value.id >= uses.size() || uses[value.id] != 1 ||
                        tested.mode != value.mode) {
                        continue;
                    }
                    const auto found = definitions.find(value.id);
                    if (found == definitions.end() ||
                        removed.contains(found->second)) {
                        continue;
                    }
                    const auto& decrement = block.instructions[found->second];
                    const auto* amount =
                        decrement.operands.size() >= 2
                            ? std::get_if<machine::ImmediateOperand>(
                                  &decrement.operands[1])
                            : nullptr;
                    if (!amount || decrement.uses.size() != 1 ||
                        decrement.uses.front() != tested ||
                        decrement.patch || decrement.has_side_effects ||
                        !((decrement.opcode == Opcode::AddImm &&
                           (amount->value & all_ones) == all_ones) ||
                          (decrement.opcode == Opcode::SubImm &&
                           amount->value == 1))) {
                        continue;
                    }
                    // The decrement borrows exactly when x is zero; the
                    // other arm replaces it when the condition picks it.
                    const bool keep_on_borrow = equal == (arm == 1U);
                    const auto other = select.uses[3U - arm];
                    const auto other_operand = select.operands[4U - arm];
                    select.condition_predicate = Opcode::SubBorrowImm;
                    select.uses = {tested, other};
                    select.operands = {
                        select.operands[0],
                        machine::ImmediateOperand{keep_on_borrow ? 1U : 0U,
                                                  0, machine::i64, false},
                        other_operand};
                    removed.insert(found->second);
                    break;
                }
            }
            for (const auto& definition : select.defs) {
                if (definition.kind == machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> kept;
        kept.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            if (!removed.contains(index)) {
                kept.push_back(std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(kept);
    }
}

Opcode MachineLowerer::inverted_equality(Opcode op) {
    switch (op) {
    case Opcode::CmpEq: return Opcode::CmpNe;
    case Opcode::CmpNe: return Opcode::CmpEq;
    case Opcode::CmpEqImm: return Opcode::CmpNeImm;
    case Opcode::CmpNeImm: return Opcode::CmpEqImm;
    case Opcode::TestEq: return Opcode::TestNe;
    case Opcode::TestNe: return Opcode::TestEq;
    case Opcode::TestEqImm: return Opcode::TestNeImm;
    case Opcode::TestNeImm: return Opcode::TestEqImm;
    default: return Opcode::Invalid;
    }
}

// A materialized `(x & C) == 0` or `!= 0` tests the bits in place:
// TEST and SETcc instead of AND, CMP, and SETcc. Branches and selects
// fuse the same form themselves; this takes the comparisons they leave.
void MachineLowerer::fold_masked_zero_tests() {
    if (!options_.machine_combine) return;
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto& use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, std::size_t> definitions;
        std::unordered_set<std::size_t> removed;
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& compare = block.instructions[index];
            // Keep a single-use comparison in place and produce the
            // inverted boolean there, even for a materialized result.
            if (compare.opcode == Opcode::Iszero && !compare.patch &&
                !compare.has_side_effects && compare.defs.size() == 1 &&
                compare.uses.size() == 1 && compare.defs.front().kind ==
                    machine::RegisterKind::Virtual) {
                const auto input = compare.uses.front();
                const auto found = input.kind == machine::RegisterKind::Virtual &&
                        input.id < uses.size() && uses[input.id] == 1
                    ? definitions.find(input.id) : definitions.end();
                if (found != definitions.end() && !removed.contains(found->second)) {
                    auto& predicate = block.instructions[found->second];
                    const auto inverse = inverted_equality(decode_opcode(predicate.opcode));
                    if (inverse != Opcode::Invalid && !predicate.patch &&
                        !predicate.has_side_effects && predicate.defs.size() == 1 &&
                        predicate.defs.front() == input &&
                        compare.defs.front().mode == input.mode) {
                        predicate.opcode = inverse;
                        predicate.defs = compare.defs;
                        definitions[compare.defs.front().id] = found->second;
                        removed.insert(index);
                        continue;
                    }
                }
            }
            const bool equal = compare.opcode == Opcode::CmpEqImm;
            if ((equal || compare.opcode == Opcode::CmpNeImm) &&
                compare.defs.size() == 1 && compare.uses.size() == 1 &&
                compare.operands.size() == 2 && !compare.patch &&
                !compare.has_side_effects) {
                const auto* zero = std::get_if<machine::ImmediateOperand>(
                    &compare.operands[1]);
                const auto masked = compare.uses.front();
                const auto found = masked.kind ==
                                           machine::RegisterKind::Virtual &&
                                       masked.id < uses.size() &&
                                       uses[masked.id] == 1
                    ? definitions.find(masked.id)
                    : definitions.end();
                if (zero && zero->value == 0 && zero->high == 0 &&
                    found != definitions.end() &&
                    !removed.contains(found->second)) {
                    const auto& mask = block.instructions[found->second];
                    if (mask.opcode == Opcode::AndImm &&
                        mask.uses.size() == 1 &&
                        mask.operands.size() >= 2 && !mask.patch &&
                        !mask.has_side_effects &&
                        mask.defs.front().mode == masked.mode) {
                        compare.opcode = equal ? Opcode::TestEqImm
                                               : Opcode::TestNeImm;
                        compare.uses = mask.uses;
                        compare.operands = {mask.operands.front(),
                                            mask.operands.back()};
                        removed.insert(found->second);
                    }
                }
            }
            for (const auto& definition : compare.defs) {
                if (definition.kind == machine::RegisterKind::Virtual) {
                    definitions[definition.id] = index;
                }
            }
        }
        if (removed.empty()) continue;
        std::vector<machine::Instruction> kept;
        kept.reserve(block.instructions.size() - removed.size());
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            if (!removed.contains(index)) {
                kept.push_back(std::move(block.instructions[index]));
            }
        }
        block.instructions = std::move(kept);
    }
}

} // namespace cross::x86_64
