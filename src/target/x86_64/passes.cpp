// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_transform.hpp"
#include "target/x86_64/bit_operations.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <ranges>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

bool MachineLowerer::immediate_binary_opcode(
    machine::TargetOpcodeId opcode) {
    return opcode == Opcode::Add || opcode == Opcode::Sub ||
           opcode == Opcode::Mul || opcode == Opcode::And ||
           opcode == Opcode::Or || opcode == Opcode::Xor ||
           opcode == Opcode::Shl || opcode == Opcode::ShrS ||
           opcode == Opcode::ShrU || opcode == Opcode::Rotl ||
           opcode == Opcode::Rotr ||
           has_property(opcode, OpcodeProperty::Comparison);
}

machine::TargetOpcodeId MachineLowerer::binary_base_opcode(
    machine::TargetOpcodeId opcode) {
    return x86_64::base_opcode(opcode);
}

bool MachineLowerer::immediate_commutative_opcode(
    machine::TargetOpcodeId opcode) {
    return opcode == Opcode::Add || opcode == Opcode::Mul ||
           opcode == Opcode::And || opcode == Opcode::Or ||
           opcode == Opcode::Xor;
}

bool MachineLowerer::encodable_binary_immediate(
    machine::TargetOpcodeId opcode,
    const machine::ImmediateOperand& immediate,
    unsigned bits) {
    if (bits == 128) {
        return opcode == Opcode::Shl || opcode == Opcode::ShrS ||
               opcode == Opcode::ShrU;
    }
    if (immediate.high != 0 || bits > 64) return false;
    // A dword AND clears the high half of the result.
    if (opcode == Opcode::And && immediate.value <= UINT32_MAX) return true;
    if (opcode == Opcode::Shl || opcode == Opcode::ShrS ||
        opcode == Opcode::ShrU || opcode == Opcode::Rotl ||
        opcode == Opcode::Rotr || bits <= 32) {
        return true;
    }
    const auto signed_value =
        static_cast<std::int64_t>(immediate.value);
    return signed_value >= std::numeric_limits<std::int32_t>::min() &&
           signed_value <= std::numeric_limits<std::int32_t>::max();
}

void MachineLowerer::select_binary_immediates() {
    if (!options_.machine_combine && !hir_.function(current_.source).naked) return;
    std::vector<std::optional<machine::ImmediateOperand>> constants(
        current_.virtual_registers.size());
    std::vector<unsigned> uses(current_.virtual_registers.size());
    for (const auto& block : current_.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Constant &&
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
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::unordered_map<std::uint32_t, machine::Register> scans;
        for (auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Clz && options_.machine_dce &&
                instruction.defs.front().kind == machine::RegisterKind::Virtual &&
                uses[instruction.defs.front().id] == 1 &&
                instruction.uses.front().kind == machine::RegisterKind::Virtual) {
                const auto input = instruction.uses.front();
                const auto path = bit_operation_instructions(
                    subtarget_, CostedBitOperation::CountLeadingZeros, input.mode.bits);
                if (!path.empty() && (path.front() == Instruction::Bsrl ||
                                      path.front() == Instruction::Bsrq))
                    scans.emplace(instruction.defs.front().id, input);
            }
            if (instruction.kind != machine::InstructionKind::Target ||
                !immediate_binary_opcode(instruction.opcode) ||
                instruction.uses.size() != 2 ||
                instruction.operands.size() < 2) {
                continue;
            }
            // (width - 1) - clz(x) is BSR's index, or -1 for zero.
            // Bypass the count so DCE can retire its debug location.
            if (instruction.opcode == Opcode::Sub && !scans.empty() && !instruction.patch) {
                const auto left = instruction.uses.front();
                const auto right = instruction.uses.back();
                const auto scan = scans.find(right.id);
                if (left.kind == machine::RegisterKind::Virtual && left.mode.bits == 32 &&
                    right.kind == machine::RegisterKind::Virtual && scan != scans.end() &&
                    constants[left.id] && !constants[left.id]->high &&
                    constants[left.id]->value + 1 == scan->second.mode.bits) {
                    instruction.opcode = Opcode::HighBit;
                    instruction.uses = {scan->second};
                    instruction.operands = {register_operand(scan->second)};
                    --uses[left.id];
                    continue;
                }
            }
            // 0 - x is NEG, which needs no register for the zero.
            if (const auto zero = instruction.uses.front();
                instruction.opcode == Opcode::Sub &&
                zero.kind == machine::RegisterKind::Virtual &&
                zero.id < constants.size() && constants[zero.id] &&
                constants[zero.id]->value == 0 &&
                constants[zero.id]->high == 0 && zero.mode.bits <= 64) {
                instruction.opcode = Opcode::Neg;
                instruction.uses.erase(instruction.uses.begin());
                instruction.operands.erase(instruction.operands.begin());
                if (uses[zero.id] != 0) --uses[zero.id];
                continue;
            }
            if (immediate_commutative_opcode(instruction.opcode) &&
                instruction.uses.front().kind ==
                    machine::RegisterKind::Virtual &&
                instruction.uses.back().kind ==
                    machine::RegisterKind::Virtual &&
                constants[instruction.uses.front().id] &&
                !constants[instruction.uses.back().id]) {
                std::swap(instruction.uses[0], instruction.uses[1]);
                std::swap(instruction.operands[0],
                          instruction.operands[1]);
            }
            const auto constant = instruction.uses.back();
            if (constant.kind != machine::RegisterKind::Virtual ||
                constant.id >= constants.size() ||
                !constants[constant.id]) {
                continue;
            }
            const auto bits = instruction.uses.front().mode.bits;
            auto immediate = *constants[constant.id];
            // Loop bounds can retain a promoted constant such as
            // 0xffffffff for a signed word comparison against -1.
            // Encode the same bits as the register form would read.
            if ((bits == 8 || bits == 16) && immediate.mode.bits > bits &&
                has_property(instruction.opcode, OpcodeProperty::Comparison)) {
                immediate.value &= (std::uint64_t{1} << bits) - 1;
                immediate.mode = instruction.uses.front().mode;
            }
            // Unsigned comparisons at the signed boundary are just sign
            // tests.  Besides selecting the shorter TEST/Jcc form later,
            // canonicalizing here removes an otherwise unencodable i64
            // literal and its long-lived register.
            std::optional<machine::TargetOpcodeId> sign_comparison;
            if (immediate.high == 0 && bits >= 1 && bits <= 64 &&
                has_property(instruction.opcode,
                             OpcodeProperty::Comparison)) {
                const auto sign_bit = std::uint64_t{1} << (bits - 1U);
                const auto mask = bits == 64
                    ? std::numeric_limits<std::uint64_t>::max()
                    : (std::uint64_t{1} << bits) - 1U;
                const auto literal = immediate.value & mask;
                if ((instruction.opcode == Opcode::CmpUlt &&
                     literal == sign_bit) ||
                    (instruction.opcode == Opcode::CmpUle &&
                     literal == sign_bit - 1U)) {
                    sign_comparison = Opcode::CmpSgeImm;
                } else if ((instruction.opcode == Opcode::CmpUge &&
                            literal == sign_bit) ||
                           (instruction.opcode == Opcode::CmpUgt &&
                            literal == sign_bit - 1U)) {
                    sign_comparison = Opcode::CmpSltImm;
                }
            }
            if (sign_comparison) {
                instruction.opcode = *sign_comparison;
                instruction.operands[1] = machine::ImmediateOperand{
                    0, 0, instruction.uses.front().mode, true};
                instruction.uses.pop_back();
                if (uses[constant.id] != 0) --uses[constant.id];
                continue;
            }
            if (!encodable_binary_immediate(
                    instruction.opcode, immediate, bits)) {
                continue;
            }
            instruction.opcode = immediate_opcode(instruction.opcode);
            instruction.operands[1] = immediate;
            instruction.uses.pop_back();
            if (uses[constant.id] != 0) --uses[constant.id];
        }
    }
    for (auto& block : current_.blocks) {
        std::erase_if(
            block.instructions,
            [&](const machine::Instruction& instruction) {
                return (instruction.opcode == Opcode::Constant ||
                        instruction.opcode == Opcode::Fconstant) &&
                       instruction.defs.size() == 1 &&
                       instruction.defs.front().kind ==
                           machine::RegisterKind::Virtual &&
                       instruction.defs.front().id < uses.size() &&
                       uses[instruction.defs.front().id] == 0;
            });
    }
}

// For four successive integer prefixes ending in S, their sum is
// 4*S - (x1 + 2*(x2+x3) + x3). Share the last pair with S. Two
// scaled addresses leave only one add on the running sum's cycle.
void MachineLowerer::balance_prefix_sums(machine::Block& block, std::span<const unsigned> reads) {
    using Reg = machine::Register;
    using Op = machine::Instruction;
    if (!options_.tree_reassoc ||
        std::ranges::find(block.successors, block.id) == block.successors.end())
        return;
    std::vector<std::pair<Reg, Reg>> carried;
    std::unordered_map<std::uint32_t, const Op*> additions;
    for (const auto& op : block.instructions) {
        if (op.defs.size() != 1 || op.defs[0].kind != machine::RegisterKind::Virtual) continue;
        const auto dst = op.defs[0];
        if (dst.mode.bits != 32 && dst.mode.bits != 64) continue;
        if (op.opcode == Opcode::Phi) {
            for (std::size_t i = 0; i + 1 < op.operands.size(); i += 2) {
                if (std::get<machine::BlockOperand>(op.operands[i]).target == block.id)
                    carried.emplace_back(dst, std::get<machine::RegisterOperand>(op.operands[i + 1]).value);
            }
        } else if (op.opcode == Opcode::Add && op.uses.size() == 2 &&
                   speculatable_guard_instruction(op) && op.ties.empty() &&
                   std::ranges::all_of(op.uses, [&](Reg r) {
                       return r.kind == machine::RegisterKind::Virtual && r.mode == dst.mode;
                   })) {
            additions.emplace(dst.id, &op);
        }
    }
    if (carried.size() < 2 || additions.size() < 8) return;
    const auto add = [&](Reg r) -> const Op* {
        const auto it = additions.find(r.id);
        return it != additions.end() && it->second->defs[0] == r ? it->second : nullptr;
    };
    for (const auto& [initial, sum] : carried) {
        std::array<Reg, 4> prefix, term;
        auto cursor = sum;
        auto remaining = prefix.size();
        while (remaining) {
            const auto* op = add(cursor);
            if (!op || (remaining != prefix.size() && reads[cursor.id] != 2)) break;
            const auto lane = --remaining;
            const auto left = op->uses.front();
            const bool first = lane ? add(left) && reads[left.id] == 2 : left == initial;
            prefix[lane] = cursor;
            term[lane] = op->uses[first ? 1 : 0];
            cursor = op->uses[first ? 0 : 1];
        }
        if (remaining || cursor != initial) continue;
        const bool wide = sum.mode.bits == 64;
        const auto plus = wide ? Instruction::Addq : Instruction::Addl;
        const auto lea = wide ? Instruction::Leaq : Instruction::Leal;
        const auto issue = [&](Instruction op) {
            return subtarget_.instruction_cost(InstructionCostId{op}).issue;
        };
        if (2 * issue(lea) + issue(wide ? Instruction::Subq : Instruction::Subl) > 3 * issue(plus) ||
            subtarget_.latency(lea) >= 3 * subtarget_.latency(plus)) continue;

        for (const auto& [prior, total] : carried) {
            const auto* root = add(total);
            if (!root || total == sum || total.mode != sum.mode) continue;
            // Match any addition tree of the prefixes and the second
            // accumulator. Only the two final sums may escape.
            std::vector<Reg> leaves(prefix.begin(), prefix.end());
            leaves.push_back(prior);
            std::vector<const Op*> tree;
            const auto match = [&](auto&& self, Reg r) -> bool {
                const auto found = std::ranges::find(leaves, r);
                if (found != leaves.end()) {
                    leaves.erase(found);
                    return true;
                }
                const auto* op = add(r);
                if (!op || tree.size() == 4 || (r != total && reads[r.id] != 1)) return false;
                tree.push_back(op);
                return self(self, op->uses[0]) && self(self, op->uses[1]);
            };
            if (!match(match, total) || !leaves.empty()) continue;
            for (const auto reg : prefix) tree.push_back(add(reg));
            const auto replaced = [&](const Op& op) { return std::ranges::find(tree, &op) != tree.end(); };
            const std::span<const Op> before(block.instructions.data(), root);
            if (std::ranges::any_of(before, [&](const Op& op) {
                    return !phi_instruction(op) && !replaced(op) &&
                        (op.kind == machine::InstructionKind::Call ||
                         std::ranges::find(op.uses, sum) != op.uses.end());
                })) continue;

            std::vector<Op> code;
            const auto emit = [&](Reg a, Reg b, Reg dst, unsigned scale = 1, bool subtract = false) {
                const auto kind = scale != 1 ? Opcode::IndexedAddress : subtract ? Opcode::Sub : Opcode::Add;
                auto op = target_instruction(kind, root->location);
                op.inline_site = root->inline_site;
                op.defs = {dst};
                op.uses = {a, b};
                op.operands = {register_operand(a), register_operand(b)};
                if (scale != 1) {
                    op.operands.push_back(immediate_operand(scale, 0, machine::i64));
                    if (!wide) op.operands.push_back(immediate_operand(0, 0, machine::i64));
                }
                code.push_back(std::move(op));
                return dst;
            };
            const auto temp = [&] { return integer_temporary(sum.mode, root->location); };
            for (auto& op : block.instructions) {
                if (&op == root) {
                    const auto hi = emit(term[2], term[3], temp());
                    const auto lo = emit(term[0], term[1], temp());
                    const auto weighted = emit(term[3], hi, temp(), 2);
                    const auto group = emit(lo, hi, temp());
                    const auto bias = emit(weighted, term[1], temp());
                    emit(initial, group, sum);
                    const auto adjusted = emit(prior, bias, temp(), 1, true);
                    emit(adjusted, sum, total, 4);
                } else if (!replaced(op)) {
                    code.push_back(std::move(op));
                }
            }
            block.instructions = std::move(code);
            return;
        }
    }
}

void MachineLowerer::combine_machine_immediates() {
    if (!options_.machine_combine) return;
    // Count executable uses. The location tracker checks which virtual
    // values survive the folds and which registers actually hold them.
    if (options_.combine_addresses) {
        // A scaled summand carried into a block occupies a register for
        // its whole live range. Absorb single-use shifts and, for speed,
        // doublings into the SIB.
        const auto count = current_.virtual_registers.size();
        struct Scaling {
            machine::Register source;
            machine::BlockId block;
            unsigned factor, reads;
        };
        std::vector<std::optional<Scaling>> scaled(count);
        std::optional<std::vector<unsigned>> depths;
        std::vector<unsigned> reads(count);
        for (const auto& block : current_.blocks) {
            for (const auto& op : block.instructions) {
                for (const auto r : op.uses)
                    if (r.kind == machine::RegisterKind::Virtual) ++reads[r.id];
                if (op.defs.size() != 1 || op.uses.empty() || op.patch || op.has_side_effects ||
                    op.uses[0].kind != machine::RegisterKind::Virtual ||
                    op.defs[0].kind != machine::RegisterKind::Virtual) continue;
                if (op.opcode == Opcode::Add && op.uses.size() == 2 && op.uses[0] == op.uses[1] &&
                    options_.optimize_for == OptimizationGoal::Speed)
                    scaled[op.defs[0].id] = Scaling{op.uses[0], block.id, 2, 2};
                if ((op.opcode == Opcode::ShlImm || op.opcode == Opcode::MulImm) && op.uses.size() == 1 &&
                    op.operands.size() == 2) {
                    const auto* by = std::get_if<machine::ImmediateOperand>(&op.operands[1]);
                    const auto factor = !by || by->high ? 0 : op.opcode == Opcode::MulImm ? by->value :
                        by->value <= 3 ? std::uint64_t{1} << by->value : 0;
                    if (factor == 2 || factor == 4 || factor == 8)
                        scaled[op.defs[0].id] = Scaling{op.uses[0], block.id, static_cast<unsigned>(factor), 1};
                }
            }
        }
        for (auto& block : current_.blocks) {
            for (auto& op : block.instructions) {
                if (op.opcode != Opcode::Add || op.uses.size() != 2 || op.uses[0] == op.uses[1] ||
                    op.defs.size() != 1 || op.patch || op.has_side_effects ||
                    (op.defs[0].mode.bits != 32 && op.defs[0].mode.bits != 64)) continue;
                for (unsigned i = 0; i < 2; ++i) {
                    auto index = op.uses[i];
                    if (index.kind != machine::RegisterKind::Virtual || reads[index.id] != 1) continue;
                    unsigned scale = 1, expected = 1;
                    while (index.kind == machine::RegisterKind::Virtual && scaled[index.id] &&
                           scale * scaled[index.id]->factor <= 8 && reads[index.id] == expected) {
                        const auto& step = *scaled[index.id];
                        // Folding an outer addition into an inner SIB can
                        // spend an address-generation port each iteration.
                        if (step.block != block.id) {
                            if (!depths) depths = native::loop_depths(current_);
                            if ((*depths)[step.block.value] < (*depths)[block.id.value]) break;
                        }
                        index = step.source;
                        scale *= step.factor;
                        expected = step.reads;
                    }
                    if (scale == 1 || index.mode != op.defs[0].mode) continue;
                    const auto base = op.uses[1 - i];
                    op.opcode = Opcode::IndexedAddress;
                    op.uses = {base, index};
                    op.operands = {register_operand(base), register_operand(index),
                                   immediate_operand(scale, 0, machine::i64)};
                    if (op.defs[0].mode.bits == 32)
                        op.operands.push_back(immediate_operand(0, 0, machine::i64));
                    break;
                }
            }
        }
        for (auto& block : current_.blocks) balance_prefix_sums(block, reads);
    }
    bool changed = true;
    while (changed) {
        changed = false;
        std::vector<unsigned> uses(
            current_.virtual_registers.size());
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
            using Summand = std::pair<machine::Instruction*, unsigned>;
            std::unordered_map<std::uint32_t, std::vector<Summand>> sums;
            for (std::size_t index = 0;
                 index < block.instructions.size(); ++index) {
                auto& instruction = block.instructions[index];
                const auto additive = [](
                    machine::TargetOpcodeId opcode) {
                    return opcode == Opcode::AddImm ||
                           opcode == Opcode::SubImm;
                };
                // C - (x & M) borrows no bits if C contains M. Consume
                // the masked register with XOR instead of loading C.
                if (instruction.opcode == Opcode::Sub && instruction.uses.size() == 2 &&
                    instruction.defs.size() == 1 && !instruction.patch && !instruction.has_side_effects &&
                    options_.optimize_for == OptimizationGoal::Speed) {
                    const auto local = [&](machine::Register reg) -> const machine::Instruction* {
                        if (reg.kind != machine::RegisterKind::Virtual || uses[reg.id] != 1) return nullptr;
                        const auto it = definitions.find(reg.id);
                        if (it == definitions.end() || removed.contains(it->second)) return nullptr;
                        return &block.instructions[it->second];
                    };
                    const auto* constant = local(instruction.uses[0]);
                    const auto* mask = local(instruction.uses[1]);
                    const auto bits = instruction.defs.front().mode.bits;
                    if (constant && constant->opcode == Opcode::Constant && !constant->patch &&
                        constant->operands.size() == 1 && !constant->has_side_effects &&
                        std::holds_alternative<machine::ImmediateOperand>(constant->operands.front()) &&
                        mask && mask->opcode == Opcode::AndImm && !mask->patch &&
                        (bits == 32 || bits == 64) &&
                        instruction.uses[0].mode == instruction.uses[1].mode &&
                        instruction.uses[0].mode == instruction.defs.front().mode) {
                        const auto literal = std::get<machine::ImmediateOperand>(constant->operands.front());
                        const auto field = std::get<machine::ImmediateOperand>(mask->operands[1]);
                        const auto issue = [&](Instruction op) {
                            return subtarget_.instruction_cost(InstructionCostId{op}).issue;
                        };
                        if (!(field.value & ~literal.value) &&
                            encodable_binary_immediate(Opcode::Xor, literal, bits) &&
                            issue(bits == 32 ? Instruction::Xorl : Instruction::Xorq) <
                                issue(bits == 32 ? Instruction::Subl : Instruction::Subq) +
                                issue(bits == 32 ? Instruction::Movl : Instruction::Movq)) {
                            removed.insert(definitions.at(instruction.uses[0].id));
                            instruction.opcode = Opcode::XorImm;
                            instruction.uses = {instruction.uses[1]};
                            instruction.operands = {register_operand(instruction.uses.front()), literal};
                            changed = true;
                        }
                    }
                }
                // LEA can absorb an offset on either summand. For a
                // shared bias, commit only when every use can fold.
                if (!optimizing_for_size(options_) && options_.combine_addresses &&
                    instruction.opcode == Opcode::Add &&
                    instruction.uses.size() == 2 && instruction.defs.size() == 1 &&
                    !instruction.patch && !instruction.has_side_effects &&
                    (instruction.defs[0].mode.bits == 32 || instruction.defs[0].mode.bits == 64)) {
                    // A tentative shared fold can fail at a later use.
                    // Give an independent one-use offset first choice.
                    const auto lhs = instruction.uses[0];
                    const auto rhs = instruction.uses[1];
                    const unsigned first = lhs.kind == machine::RegisterKind::Virtual &&
                        rhs.kind == machine::RegisterKind::Virtual &&
                        uses[lhs.id] > 1 && uses[rhs.id] == 1 ? 1U : 0U;
                    for (const auto i : {first, 1U - first}) {
                        const auto reg = instruction.uses[i];
                        if (reg.kind != machine::RegisterKind::Virtual) continue;
                        if (uses[reg.id] > 1) {
                            const bool wide = reg.mode.bits == 64;
                            if (options_.optimize_for != OptimizationGoal::Speed ||
                                subtarget_.instruction_cost(wide ? Instruction::Leaq : Instruction::Leal).issue >
                                subtarget_.instruction_cost(wide ? Instruction::Addq : Instruction::Addl).issue)
                                continue;
                        }
                        const auto found = definitions.find(reg.id);
                        if (found == definitions.end() || removed.contains(found->second)) continue;
                        // Keep the independent offset when delaying it
                        // would extend a live range across fixed GPR uses.
                        if (std::ranges::any_of(std::span{block.instructions}.subspan(
                                found->second + 1, index - found->second - 1), [](const auto& op) {
                                return division_or_high_product(op.opcode) ||
                                       op.kind == machine::InstructionKind::Call;
                            })) continue;
                        const auto& offset = block.instructions[found->second];
                        if (!additive(offset.opcode) || offset.patch || offset.has_side_effects ||
                            offset.uses.size() != 1 || offset.operands.size() != 2 ||
                            offset.defs.size() != 1 || offset.uses[0].mode != reg.mode ||
                            reg.mode != instruction.defs[0].mode) continue;
                        const auto sole_input = [&](machine::Register input) -> const machine::Instruction* {
                            if (input.kind != machine::RegisterKind::Virtual || uses[input.id] != 1)
                                return nullptr;
                            const auto def = definitions.find(input.id);
                            return def == definitions.end() ? nullptr : &block.instructions[def->second];
                        };
                        // A scaled product can already carry the displacement.
                        // Leave it off the dependency chain of the other input.
                        const auto* producer = sole_input(offset.uses.front());
                        if (producer && producer->opcode == Opcode::MulImm) {
                            const auto factor = std::get<machine::ImmediateOperand>(producer->operands[1]).value;
                            if (factor == 3 || factor == 5 || factor == 9) continue;
                        }
                        // An ADD can consume the other input directly from memory.
                        const auto* other = sole_input(instruction.uses[1 - i]);
                        if (options_.fold_memory_operands && other &&
                            (other->opcode == Opcode::PointerLoad || other->opcode == Opcode::IndexedLoad))
                            continue;
                        const auto literal = std::get<machine::ImmediateOperand>(offset.operands[1]);
                        const auto bits = offset.opcode == Opcode::SubImm ? -literal.value : literal.value;
                        const auto displacement = static_cast<std::int32_t>(bits);
                        if (reg.mode.bits == 64 && static_cast<std::int64_t>(bits) != displacement) continue;
                        const auto fold = [&](machine::Instruction& sum, unsigned arm) {
                            sum.opcode = Opcode::IndexedAddress;
                            sum.uses[arm] = offset.uses[0];
                            sum.operands[arm] = register_operand(offset.uses[0]);
                            sum.operands.push_back(immediate_operand(1, 0, machine::i64));
                            sum.operands.push_back(immediate_operand(
                                static_cast<std::uint64_t>(displacement), 0, machine::i64));
                        };
                        if (uses[reg.id] > 1) {
                            auto& pending = sums[reg.id];
                            pending.emplace_back(&instruction, i);
                            if (pending.size() < uses[reg.id]) break;
                            for (const auto& [sum, arm] : pending) fold(*sum, arm);
                        } else {
                            fold(instruction, i);
                        }
                        removed.insert(found->second);
                        changed = true;
                        break;
                    }
                }
                if (additive(instruction.opcode) &&
                    instruction.uses.size() == 1 &&
                    instruction.defs.size() == 1 &&
                    instruction.operands.size() >= 2 &&
                    instruction.uses.front().kind ==
                        machine::RegisterKind::Virtual) {
                    const auto source = instruction.uses.front();
                    const auto found = definitions.find(source.id);
                    if (found != definitions.end() &&
                        uses[source.id] == 1 &&
                        !removed.contains(found->second)) {
                        const auto& prior =
                            block.instructions[found->second];
                        if (additive(prior.opcode) &&
                            prior.uses.size() == 1 &&
                            prior.defs.size() == 1 &&
                            prior.operands.size() >= 2 &&
                            prior.uses.front().mode == source.mode) {
                            const auto* first = std::get_if<
                                machine::ImmediateOperand>(
                                &prior.operands[1]);
                            const auto* second = std::get_if<
                                machine::ImmediateOperand>(
                                &instruction.operands[1]);
                            if (first && second && first->high == 0 &&
                                second->high == 0) {
                                const auto bits = source.mode.bits;
                                const auto mask = bits == 64
                                    ? std::numeric_limits<
                                          std::uint64_t>::max()
                                    : (std::uint64_t{1} << bits) - 1U;
                                const auto delta = [&](
                                    const machine::Instruction& item,
                                    std::uint64_t immediate) {
                                    return item.opcode == Opcode::SubImm
                                        ? (std::uint64_t{0} - immediate) &
                                              mask
                                        : immediate & mask;
                                };
                                const auto combined =
                                    (delta(prior, first->value) +
                                     delta(instruction,
                                           second->value)) & mask;
                                const auto negative =
                                    (std::uint64_t{0} - combined) & mask;
                                auto immediate = *second;
                                immediate.value = combined;
                                auto subtrahend = immediate;
                                subtrahend.value = negative;
                                if (encodable_binary_immediate(
                                        Opcode::Add, immediate, bits)) {
                                    instruction.uses.front() =
                                        prior.uses.front();
                                    instruction.operands.front() =
                                        prior.operands.front();
                                    if (combined == 0) {
                                        instruction.opcode =
                                            Opcode::Reinterpret;
                                        instruction.operands.resize(1);
                                    } else if (negative < combined &&
                                               encodable_binary_immediate(
                                                   Opcode::Sub, subtrahend, bits)) {
                                        instruction.opcode =
                                            Opcode::SubImm;
                                        instruction.operands[1] =
                                            subtrahend;
                                    } else {
                                        instruction.opcode =
                                            Opcode::AddImm;
                                        instruction.operands[1] =
                                            immediate;
                                    }
                                    removed.insert(found->second);
                                    changed = true;
                                }
                            }
                        }
                    }
                }
                for (const auto& definition : instruction.defs) {
                    if (definition.kind ==
                        machine::RegisterKind::Virtual) {
                        definitions[definition.id] = index;
                    }
                }
            }
            if (!removed.empty()) {
                std::vector<machine::Instruction> compact;
                compact.reserve(block.instructions.size() -
                                removed.size());
                for (std::size_t index = 0;
                     index < block.instructions.size(); ++index) {
                    if (!removed.contains(index)) {
                        compact.push_back(std::move(
                            block.instructions[index]));
                    }
                }
                block.instructions = std::move(compact);
            }
        }
    }
}

void MachineLowerer::eliminate_redundant_machine_expressions() {
    if (!options_.machine_cse) return;
    const auto eligible = [](const machine::Instruction& instruction) {
        const auto opcode = instruction.opcode;
        return instruction.uses.size() == 1 &&
               instruction.operands.size() >= 2 &&
               std::holds_alternative<machine::ImmediateOperand>(
                   instruction.operands[1]) &&
               (opcode == Opcode::AddImm ||
                opcode == Opcode::SubImm ||
                opcode == Opcode::AndImm ||
                opcode == Opcode::OrImm ||
                opcode == Opcode::XorImm ||
                opcode == Opcode::ShlImm ||
                opcode == Opcode::ShrSImm ||
                opcode == Opcode::ShrUImm);
    };
    (void)native::eliminate_redundant_expressions(current_, eligible);
}

void MachineLowerer::eliminate_redundant_machine_loads() {
    if (!options_.machine_load_cse) return;
    const auto eligible = [](const machine::Instruction& instruction) {
        const auto& opcode = instruction.opcode;
        return opcode == Opcode::Load || opcode == Opcode::Fload ||
            opcode == Opcode::Vload ||
            opcode == Opcode::PointerLoad ||
            opcode == Opcode::FpointerLoad ||
            opcode == Opcode::VpointerLoad ||
            opcode == Opcode::IndexedLoad ||
            opcode == Opcode::FindexedLoad ||
            opcode == Opcode::VindexedLoad ||
            opcode == Opcode::GlobalLoad ||
            opcode == Opcode::FglobalLoad ||
            opcode == Opcode::VglobalLoad;
    };
    (void)native::eliminate_redundant_loads(current_, eligible);
}

void MachineLowerer::combine_division_results(bool wide_only) {
    (void)native::fuse_division_results(current_,
        [wide_only](const machine::Instruction& instruction) -> std::optional<native::DivisionKind> {
            const auto opcode = instruction.opcode;
            if (instruction.uses.empty() || (wide_only && instruction.uses.front().mode.bits != 128) ||
                (opcode != Opcode::Sdiv && opcode != Opcode::Udiv &&
                 opcode != Opcode::Srem && opcode != Opcode::Urem))
                return std::nullopt;
            return native::DivisionKind{opcode == Opcode::Sdiv || opcode == Opcode::Udiv,
                                        opcode == Opcode::Sdiv || opcode == Opcode::Srem};
        },
        Opcode::Sdivrem, Opcode::Udivrem);
}

void MachineLowerer::fuse_scalar_division_results() {
    if (options_.machine_combine) combine_division_results(false);
}

} // namespace cross::x86_64
