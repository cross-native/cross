// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "backend/native/variable_locations.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_permutation.hpp"
#include "middle/mir_transform.hpp"
#include "target/x86_64/copies.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/literals.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"
#include "target/x86_64/machine_lowerer.hpp"
#include "target/x86_64/registers.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// Keep full integer words as ordinary allocation ranges when every
// producer and consumer can use them separately. A home is still needed
// for a value that reaches an unsplit operation or a storage boundary.
void MachineLowerer::split_wide_register_pairs() {
    if (!options_.machine_combine || !allocates_registers()) return;

    using Reg = machine::Register;
    using Pair = std::array<Reg, 2>;
    const auto count = current_.virtual_registers.size();
    std::vector<bool> wide(count), eligible(count);
    std::vector<std::optional<mir::ValueId>> origins(count);
    for (const auto& value : source_->values) {
        const auto& type = hir_.type(value.type);
        if (type.kind != hir::Type::Kind::Builtin ||
            (type.builtin != BuiltinType::I128 && type.builtin != BuiltinType::U128)) continue;
        if (const auto id = value_registers_[value.id.value]) {
            wide[id->value] = eligible[id->value] = true;
            origins[id->value] = value.id;
        }
    }
    if (std::ranges::none_of(wide, std::identity{})) return;
    if (options_.optimize_for == OptimizationGoal::Speed) combine_division_results(true);
    const auto is_wide = [&](Reg reg) {
        return reg.kind == machine::RegisterKind::Virtual &&
               reg.id < count && wide[reg.id];
    };

    const auto wide_product = [&](const machine::Instruction& op) {
        return op.defs.size() == 1 && is_wide(op.defs.front()) &&
            (op.opcode == Opcode::Mul || op.opcode == Opcode::WideningMultiply ||
             op.opcode == Opcode::WideningMultiplySigned);
    };
    if (!optimizing_for_size(options_) && current_.blocks.size() > 1 &&
        std::ranges::any_of(current_.blocks, [&](const auto& block) {
            return std::ranges::any_of(block.instructions, wide_product);
        })) {
        const auto live = native::virtual_liveness(current_, phi_instruction);
        for (std::size_t b = 0; b < current_.blocks.size(); ++b) {
            auto escaping = live.blocks[b].out;
            unsigned demand = 0;
            escaping.each([&](std::size_t id) {
                if (wide[id]) demand += 2;
                else if (current_.virtual_register_classes[id] ==
                         machine::VirtualRegisterClass::Integer) ++demand;
            });
            if (demand <= ordinary_bank_colors[0]) continue;
            // A multiply produces both words in fixed registers. Saving them
            // once can avoid spilling a loop-carried value on every trip.
            for (const auto& op : current_.blocks[b].instructions | std::views::reverse) {
                if (op.defs.size() != 1 || !is_wide(op.defs.front()) ||
                    !escaping.contains(op.defs.front().id)) continue;
                if (wide_product(op)) eligible[op.defs.front().id] = false;
                for (const auto reg : op.uses)
                    if (is_wide(reg)) escaping.insert(reg.id);
            }
        }
    }

    // A digit divider accepts and produces two independent words. An
    // ordinary pointer access can transport those words directly too.
    std::vector<bool> divider_word(count), volatile_word(count);
    if (options_.optimize_for == OptimizationGoal::Speed) {
        machine::for_each_instruction(current_, [&](const auto& op) {
            if (op.opcode != Opcode::Udiv && op.opcode != Opcode::Urem && op.opcode != Opcode::Udivrem &&
                op.opcode != Opcode::Sdiv && op.opcode != Opcode::Srem && op.opcode != Opcode::Sdivrem) return;
            for (const auto* regs : {&op.uses, &op.defs})
                for (const auto reg : *regs)
                    if (is_wide(reg)) divider_word[reg.id] = true;
        });
        for (const auto& value : source_->values) {
            if (!value.is_volatile_access || value.kind != mir::ValueKind::PointerStore) continue;
            if (const auto reg = value_registers_[value.operands[1].value]) volatile_word[reg->value] = true;
        }
    }
    const auto memory_pair = [&](const machine::Instruction& op) {
        const bool load = op.opcode == Opcode::PointerLoad;
        if ((!load && op.opcode != Opcode::PointerStore) || op.may_trap ||
            op.uses.size() != (load ? 1U : 2U) || op.defs.size() != (load ? 1U : 0U) ||
            (load && op.has_side_effects) || op.operands.size() != op.uses.size()) return false;
        const auto data = load ? op.defs[0] : op.uses[1];
        return is_wide(data) && divider_word[data.id] && !volatile_word[data.id];
    };
    const auto home_word = [&](const machine::Instruction& op)
        -> std::optional<unsigned> {
        if ((op.opcode != Opcode::AbiLoad && op.opcode != Opcode::AbiStore) ||
            op.operands.size() != 5) return {};
        const auto* home = std::get_if<machine::RegisterOperand>(&op.operands[0]);
        if (!home || !is_wide(home->value)) return {};
        const auto literal = [&](unsigned i) {
            return std::get<machine::ImmediateOperand>(op.operands[i]).value;
        };
        const auto* view = machine_register_view({static_cast<std::uint16_t>(literal(4))});
        if (literal(2) != 1 || literal(3) != 64 ||
            (literal(1) != 0 && literal(1) != 8) ||
            !view || view->register_class != RegisterClass::integer ||
            view->bits != 64 || view->bit_offset != 0) return {};
        return static_cast<unsigned>(literal(1) / 8);
    };
    const auto supported = [&](const machine::Instruction& op) {
        if (op.kind != machine::InstructionKind::Target || op.patch) return false;
        if (home_word(op) || memory_pair(op)) return true;
        if ((op.opcode == Opcode::Udiv || op.opcode == Opcode::Urem || op.opcode == Opcode::Udivrem ||
             op.opcode == Opcode::Sdiv || op.opcode == Opcode::Srem || op.opcode == Opcode::Sdivrem) &&
            options_.optimize_for == OptimizationGoal::Speed)
            return is_wide(op.uses.front());
        if (op.defs.size() != 1) return false;
        switch (decode_opcode(op.opcode)) {
        case Opcode::Trunc:
            return op.defs.front().mode.bits <= 64 && is_wide(op.uses.front());
        case Opcode::Zext: case Opcode::Sext:
            return is_wide(op.defs.front()) && op.uses.front().mode.bits <= 64;
        case Opcode::WideningMultiply: case Opcode::WideningMultiplySigned:
            return is_wide(op.defs.front()) && op.uses.front().mode.bits == 64;
        case Opcode::Shl: case Opcode::ShrS: case Opcode::ShrU:
        case Opcode::Add: case Opcode::Sub: case Opcode::Mul:
        case Opcode::Constant:
        case Opcode::Phi:
        case Opcode::And: case Opcode::Or: case Opcode::Xor:
        case Opcode::Not: case Opcode::Neg:
        case Opcode::ShlImm: case Opcode::ShrSImm: case Opcode::ShrUImm:
            return is_wide(op.defs.front());
        default:
            return false;
        }
    };
    // Include every wide reference in the closure. A wide value without
    // a splittable definition must keep its consumers in the home form.
    const auto wide_reference = [count](Reg reg) {
        return reg.kind == machine::RegisterKind::Virtual &&
               reg.id < count && reg.mode.bits == 128;
    };
    const auto wide_operands = [&](const machine::Instruction& op, auto apply) {
        for (const auto reg : op.defs) if (wide_reference(reg)) apply(reg);
        for (const auto reg : op.uses) if (wide_reference(reg)) apply(reg);
        for (const auto& operand : op.operands)
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                reg && wide_reference(reg->value)) apply(reg->value);
    };
    // Widening multiply reads its original operands. An extension that
    // has no other reader needs neither a low-word copy nor a high word.
    std::vector<bool> read(count), high_read(count), omitted_high(count);
    using Literals = std::array<std::optional<std::uint64_t>, 2>;
    std::unordered_map<unsigned, Literals> literals;
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (!op.patch && op.defs.size() == 1 && is_wide(op.defs.front())) {
            if (op.opcode == Opcode::Zext) literals[op.defs.front().id][1] = 0;
            if (op.opcode == Opcode::Constant) {
                const auto& value = std::get<machine::ImmediateOperand>(op.operands.front());
                literals[op.defs.front().id] = {value.value, value.high};
            }
        }
        const auto observe = [&](Reg reg) {
            if (!is_wide(reg)) return;
            read[reg.id] = true;
            if (op.opcode != Opcode::Trunc) high_read[reg.id] = true;
        };
        for (const auto reg : op.uses) observe(reg);
        for (const auto& operand : op.operands)
            if (const auto* reg = std::get_if<machine::RegisterOperand>(&operand)) observe(reg->value);
    });
    for (bool changed = true; changed;) {
        changed = false;
        machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
            bool can_split = supported(op);
            wide_operands(op, [&](Reg reg) { can_split &= eligible[reg.id]; });
            if (!can_split) wide_operands(op, [&](Reg reg) {
                if (eligible[reg.id]) {
                    eligible[reg.id] = false;
                    changed = true;
                }
            });
        });
    }

    std::vector<std::optional<Pair>> words(count);
    const auto halves = [&](Reg reg, SourceLocation location) -> Pair {
        auto& pair = words[reg.id];
        if (!pair) pair = Pair{integer_temporary(machine::i64, location),
                               integer_temporary(machine::i64, location)};
        return *pair;
    };
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        for (auto& op : block.instructions) {
            bool split = false;
            wide_operands(op, [&](Reg reg) { split |= eligible[reg.id]; });
            if (!split) {
                code.push_back(std::move(op));
                continue;
            }
            const auto pair = [&](Reg reg) { return halves(reg, op.location); };
            const auto emit = [&](Opcode opcode, Reg result,
                                  std::initializer_list<Reg> uses,
                                  std::optional<std::uint64_t> immediate = {}) {
                auto step = target_instruction(opcode, op.location);
                step.inline_site = op.inline_site;
                step.take_debug_place(op);
                step.defs = {result};
                step.uses = uses;
                if (opcode == Opcode::ShldImm || opcode == Opcode::ShrdImm) {
                    append_fixed_clobber(step, "rax", machine::i64);
                    append_fixed_clobber(step, "rcx", machine::i64);
                }
                for (auto reg : uses) step.operands.push_back(register_operand(reg));
                if (immediate) step.operands.push_back(immediate_operand(*immediate, 0, machine::i64));
                code.push_back(std::move(step));
            };
            const auto copy = [&](Reg to, Reg from) {
                auto step = boundary_copy(to, from, op, false);
                step.take_debug_place(op);
                code.push_back(std::move(step));
            };
            if (const auto word = home_word(op)) {
                const auto part = pair(std::get<machine::RegisterOperand>(op.operands[0]).value)[*word];
                if (op.opcode == Opcode::AbiLoad) copy(op.defs.front(), part);
                else copy(part, op.uses.front());
                code.back().abi_copy_endpoints = op.abi_copy_endpoints;
                continue;
            }
            if (memory_pair(op)) {
                const bool load = op.opcode == Opcode::PointerLoad;
                const auto parts = pair(load ? op.defs[0] : op.uses[1]);
                for (unsigned i = 0; i < parts.size(); ++i) {
                    auto word = op;
                    word.clobbers.clear();
                    if (load) {
                        word.defs[0] = parts[i];
                        declare_home_staging(word);
                    } else {
                        word.uses[1] = parts[i];
                        word.operands[1] = register_operand(parts[i]);
                        declare_home_staging(word, {"rax", "rcx"});
                    }
                    if (i) word.operands.push_back(immediate_operand(8, 0, machine::i64));
                    if (word.memory) {
                        word.memory->size = 8;
                        word.memory->address.offset += 8 * i;
                        if (word.memory->record_offset) *word.memory->record_offset += 8 * i;
                    }
                    code.push_back(std::move(word));
                }
                continue;
            }
            const auto opcode = decode_opcode(op.opcode);
            if (opcode == Opcode::Trunc) {
                const auto word = pair(op.uses.front())[0];
                if (op.defs.front().mode == word.mode) copy(op.defs.front(), word);
                else emit(opcode, op.defs.front(), {word});
                continue;
            }
            if ((opcode == Opcode::Zext || opcode == Opcode::Sext) &&
                options_.machine_dce && !read[op.defs.front().id]) continue;
            const bool fresh = !words[op.defs.front().id];
            const auto dst = pair(op.defs.front());
            // Reuse the existing word unless an earlier block has
            // already named the destination (e.g. a loop back edge).
            const auto forward = [&](unsigned index, Reg from) {
                if (fresh && from.kind == machine::RegisterKind::Virtual &&
                    from.mode == dst[index].mode)
                    (*words[op.defs.front().id])[index] = from;
                else copy(dst[index], from);
            };
            if (opcode == Opcode::Constant) {
                const auto& value = std::get<machine::ImmediateOperand>(op.operands.front());
                emit(Opcode::Constant, dst[0], {}, value.value);
                emit(Opcode::Constant, dst[1], {}, value.high);
            } else if (opcode == Opcode::Udiv || opcode == Opcode::Urem || opcode == Opcode::Udivrem ||
                       opcode == Opcode::Sdiv || opcode == Opcode::Srem || opcode == Opcode::Sdivrem) {
                const auto left = pair(op.uses[0]);
                const auto right = pair(op.uses[1]);
                const auto last = pair(op.defs.back());
                const bool signed_pair = opcode == Opcode::Sdiv || opcode == Opcode::Srem || opcode == Opcode::Sdivrem;
                const bool both = opcode == Opcode::Udivrem || opcode == Opcode::Sdivrem;
                op.opcode = both ? Opcode::PairUdivrem :
                    (opcode == Opcode::Urem || opcode == Opcode::Srem) ? Opcode::PairUrem : Opcode::PairUdiv;
                const auto zeros = [&](Reg input) {
                    return mir::known_leading_zeros(*source_, hir_, *origins[input.id]);
                };
                const bool left_sign = signed_pair && zeros(op.uses[0]) == 0;
                const auto divisor_zeros = zeros(op.uses[1]);
                const bool right_sign = signed_pair && divisor_zeros == 0;
                const bool single_word = divisor_zeros >= 64 &&
                    selects_digit_division(subtarget_, options_);
                op.uses = {left[0], left[1], right[0], right[1]};
                op.defs = {dst[0], dst[1]};
                if (both) op.defs.insert(op.defs.end(), last.begin(), last.end());
                op.operands.clear();
                for (const auto word : op.uses) op.operands.push_back(register_operand(word));
                op.operands.push_back(immediate_operand(left_sign, 0, machine::i8));
                op.operands.push_back(immediate_operand(right_sign, 0, machine::i8));
                op.operands.push_back(immediate_operand(single_word, 0, machine::i8));
                code.push_back(std::move(op));
            } else if (opcode == Opcode::WideningMultiply || opcode == Opcode::WideningMultiplySigned) {
                op.defs = {dst[0], dst[1]};
                code.push_back(std::move(op));
            } else if (opcode == Opcode::Mul) {
                const auto left = pair(op.uses[0]);
                const auto right = pair(op.uses[1]);
                const auto temp = [&] { return integer_temporary(machine::i64, op.location); };
                const auto lh = temp(), hl = temp(), cross = temp(), high = temp();
                emit(Opcode::Mul, lh, {left[0], right[1]});
                emit(Opcode::Mul, hl, {left[1], right[0]});
                emit(Opcode::Add, cross, {lh, hl});
                emit(Opcode::WideningMultiply, dst[0], {left[0], right[0]});
                code.back().defs.push_back(high);
                emit(Opcode::Add, dst[1], {high, cross});
            } else if (opcode == Opcode::Neg) {
                const auto input = pair(op.uses.front());
                // Truncation commutes with negation. In particular,
                // a negated extracted high word needs no upper copy.
                if (!high_read[op.defs.front().id]) {
                    emit(Opcode::Neg, dst[0], {input[0]});
                    omitted_high[op.defs.front().id] = true;
                } else {
                    emit(Opcode::PairNeg, dst[0], {input[0], input[1]});
                    code.back().defs.push_back(dst[1]);
                }
            } else if (opcode == Opcode::Zext || opcode == Opcode::Sext) {
                const auto input = op.uses.front();
                if (input.mode.bits == 64) forward(0, input);
                else emit(opcode, dst[0], {input});
                if (opcode == Opcode::Sext) emit(Opcode::ShrSImm, dst[1], {pair(op.defs.front())[0]}, 63);
                else emit(Opcode::Constant, dst[1], {}, 0);
            } else if (opcode == Opcode::Shl || opcode == Opcode::ShrS || opcode == Opcode::ShrU ||
                       opcode == Opcode::Add || opcode == Opcode::Sub) {
                const bool shift = opcode == Opcode::Shl || opcode == Opcode::ShrS || opcode == Opcode::ShrU;
                if (opcode == Opcode::Add && literals.contains(op.uses[0].id) &&
                    !literals.contains(op.uses[1].id))
                    std::swap(op.uses[0], op.uses[1]);
                const auto left = pair(op.uses[0]);
                const auto right = op.uses[1];
                auto step = target_instruction(opcode == Opcode::Shl ? Opcode::PairShl :
                    opcode == Opcode::ShrS ? Opcode::PairShrS : opcode == Opcode::ShrU ? Opcode::PairShrU :
                    opcode == Opcode::Add ? Opcode::PairAdd : Opcode::PairSub, op.location);
                step.inline_site = op.inline_site;
                step.take_debug_place(op);
                step.defs = {dst[0], dst[1]};
                step.uses = {left[0], left[1]};
                step.operands = {register_operand(left[0]), register_operand(left[1])};
                const auto known = literals.find(right.id);
                for (unsigned i = 0; i < (shift ? 1U : 2U); ++i) {
                    if (!shift && known != literals.end()) {
                        const auto word = known->second[i];
                        if (word && std::in_range<std::int32_t>(static_cast<std::int64_t>(*word))) {
                            step.operands.push_back(immediate_operand(*word, 0, machine::i64));
                            continue;
                        }
                    }
                    const auto reg = is_wide(right) ? pair(right)[i] : right;
                    step.uses.push_back(reg);
                    step.operands.push_back(register_operand(reg));
                }
                code.push_back(std::move(step));
            } else if (opcode == Opcode::Phi) {
                for (unsigned i = 0; i < 2; ++i) {
                    auto phi = op;
                    phi.defs = {dst[i]};
                    for (std::size_t j = 0; j < phi.uses.size(); ++j) {
                        phi.uses[j] = pair(phi.uses[j])[i];
                        phi.operands[j * 2 + 1] = register_operand(phi.uses[j]);
                    }
                    code.push_back(std::move(phi));
                }
            } else if (opcode == Opcode::ShlImm || opcode == Opcode::ShrSImm ||
                       opcode == Opcode::ShrUImm) {
                const auto src = pair(op.uses.front());
                const auto amount = std::get<machine::ImmediateOperand>(op.operands[1]).value % 128;
                const bool left = opcode == Opcode::ShlImm;
                const unsigned single = left ? 0 : 1;
                const unsigned across = 1 - single;
                if (amount == 0) {
                    copy(dst[0], src[0]);
                    copy(dst[1], src[1]);
                } else if (amount < 64) {
                    emit(left ? Opcode::ShldImm : Opcode::ShrdImm, dst[across],
                         {src[across], src[single]}, amount);
                    emit(opcode, dst[single], {src[single]}, amount);
                } else {
                    if (amount == 64) forward(across, src[single]);
                    else emit(opcode, dst[across], {src[single]}, amount - 64);
                    if (opcode == Opcode::ShrSImm)
                        emit(opcode, dst[single], {src[single]}, 63);
                    else
                        emit(Opcode::Constant, dst[single], {}, 0);
                }
            } else {
                const auto src = pair(op.uses.front());
                for (unsigned i = 0; i < 2; ++i) {
                    if (opcode == Opcode::Not) emit(opcode, dst[i], {src[i]});
                    else emit(opcode, dst[i], {src[i], pair(op.uses[1])[i]});
                }
            }
        }
        block.instructions = std::move(code);
    }
    // Track each surviving word with the same fragment mechanism as MIR.
    // Allocation and the location tracker decide where its range exists.
    std::unordered_map<std::uint32_t, std::uint32_t> fragments;
    for (auto& state : current_.debug_states) {
        std::vector<machine::DebugValue> pieces;
        for (auto& binding : state) {
            if (!binding.value || !is_wide(*binding.value) || !eligible[binding.value->id]) continue;
            const auto& pair = words[binding.value->id];
            const bool low_only = omitted_high[binding.value->id];
            binding.value.reset();
            if (!pair) continue;
            const auto first = static_cast<std::uint32_t>(
                source_->debug_variables.size() + current_.debug_fragments.size());
            const auto [it, inserted] = fragments.emplace(binding.variable, first);
            if (inserted) {
                const auto parent = source_->debug_variables[binding.variable].fragment.value_or(
                    mir::DebugFragment{{binding.variable}, 0, 16});
                for (unsigned i = 0; i < 2; ++i)
                    current_.debug_fragments.push_back({parent.variable, parent.offset + 8 * i, 8});
            }
            for (unsigned i = 0; i < 2; ++i) {
                machine::DebugValue piece;
                piece.variable = it->second + i;
                if (!i || !low_only) piece.value = (*pair)[i];
                pieces.push_back(piece);
            }
        }
        std::ranges::sort(pieces, {}, &machine::DebugValue::variable);
        state.insert(state.end(), pieces.begin(), pieces.end());
    }
    // The original values have no storage references after splitting.
    // Drop their unused homes even in leaf functions using the red zone.
    elide_inactive_homes(eligible);
}

void MachineLowerer::fold_shifted_truncations() {
    if (!options_.machine_combine || !options_.peephole2 || !options_.machine_dce ||
        options_.optimize_for != OptimizationGoal::Speed || !subtarget_.has_feature(Feature::Bmi2)) return;
    const auto reads = allocated_value_reads(current_);
    std::vector<const machine::Instruction*> shifts(reads.size());
    std::vector<const machine::Instruction*> truncations(reads.size());
    for (const auto& block : current_.blocks) {
        for (const auto& op : block.instructions) {
            if (op.patch || op.defs.size() != 1 ||
                op.defs.front().kind != machine::RegisterKind::Virtual) continue;
            if (op.opcode == Opcode::ShrSImm || op.opcode == Opcode::ShrUImm)
                shifts[op.defs.front().id] = &op;
            else if (op.opcode == Opcode::Trunc)
                truncations[op.defs.front().id] = &op;
        }
    }
    // A qword logical shift by at least 32 already clears its high
    // dword. Preserve that fact through a truncation read only by a zero
    // extension, before replacing the truncation with a partial rotate.
    if (subtarget_.has_instruction(Instruction::Rorxq) &&
        subtarget_.latency(Instruction::Shrq) <= subtarget_.latency(Instruction::Rorxq)) {
        for (auto& block : current_.blocks) {
            for (auto& op : block.instructions) {
                if (op.opcode != Opcode::Zext || op.patch || op.defs.front().mode.bits != 64)
                    continue;
                const auto narrow = op.uses.front();
                if (narrow.kind != machine::RegisterKind::Virtual || narrow.mode.bits != 32 ||
                    reads[narrow.id] != 1 || !truncations[narrow.id]) continue;
                const auto wide = truncations[narrow.id]->uses.front();
                if (wide.kind != machine::RegisterKind::Virtual || wide.mode.bits != 64 ||
                    reads[wide.id] != 1) continue;
                const auto* shift = shifts[wide.id];
                if (!shift || shift->opcode != Opcode::ShrUImm ||
                    std::get<machine::ImmediateOperand>(shift->operands[1]).value % 64 < 32)
                    continue;
                op.opcode = Opcode::Reinterpret;
                op.uses.front() = wide;
                op.operands.front() = register_operand(wide);
            }
        }
    }
    for (auto& block : current_.blocks) {
        for (auto& op : block.instructions) {
            if (op.opcode != Opcode::Trunc || op.patch) continue;
            const auto value = op.uses.front();
            if (value.kind != machine::RegisterKind::Virtual || reads[value.id] != 1) continue;
            const auto* shift = shifts[value.id];
            if (!shift || (value.mode.bits != 32 && value.mode.bits != 64) ||
                !subtarget_.has_instruction(value.mode.bits == 64 ? Instruction::Rorxq : Instruction::Rorxl))
                continue;
            const auto amount = std::get<machine::ImmediateOperand>(shift->operands[1]).value % value.mode.bits;
            // Only source bits enter the observed field for either kind of right shift.
            if (!amount || amount + op.defs.front().mode.bits > value.mode.bits) continue;
            op.opcode = Opcode::ExtractField;
            op.uses = shift->uses;
            // RORX encodes the effective shift count in one byte.
            op.operands = {shift->operands.front(), immediate_operand(amount, 0, machine::i8)};
        }
    }
}

void MachineLowerer::widen_dword_high_products() {
    if (!options_.machine_combine || !allocates_registers() ||
        !subtarget_.has_instruction(Instruction::Imulq)) return;

    const auto count = current_.virtual_registers.size();
    const auto reads = allocated_value_reads(current_);
    std::vector<std::optional<std::uint32_t>> constants(count);
    machine::for_each_instruction(current_, [&](const machine::Instruction& op) {
        if (op.opcode == Opcode::Constant && !op.patch &&
            op.defs.front().kind == machine::RegisterKind::Virtual &&
            op.defs.front().mode.bits == 32)
            constants[op.defs.front().id] = static_cast<std::uint32_t>(
                std::get<machine::ImmediateOperand>(op.operands.front()).value);
    });
    const bool size = options_.optimize_for == OptimizationGoal::Size ||
                      options_.optimize_for == OptimizationGoal::MinimumSize;
    if (size || options_.optimize_for == OptimizationGoal::Speed) {
        // Recover the dword high product when a qword product and its
        // shift have no other uses, so both forms share selection.
        std::vector<const machine::Instruction*> definitions(count);
        const auto single_definition = [&](machine::Register value, unsigned bits) {
            return value.kind == machine::RegisterKind::Virtual && value.mode.bits == bits &&
                reads[value.id] == 1 ? definitions[value.id] : nullptr;
        };
        for (auto& block : current_.blocks) {
            for (auto& op : block.instructions) {
                if (op.opcode == Opcode::Trunc && !op.patch && op.defs.front().mode.bits == 32) {
                    const auto* shift = single_definition(op.uses.front(), 64);
                    if (shift && (shift->opcode == Opcode::ShrUImm || shift->opcode == Opcode::ShrSImm) &&
                        std::get<machine::ImmediateOperand>(shift->operands[1]).value == 32) {
                        const auto* mul = single_definition(shift->uses.front(), 64);
                        if (mul && mul->opcode == Opcode::Mul && !mul->patch) {
                            const auto* left = single_definition(mul->uses[0], 64);
                            const auto* right = single_definition(mul->uses[1], 64);
                            if (left && right && left->opcode == right->opcode &&
                                (left->opcode == Opcode::Sext || left->opcode == Opcode::Zext) &&
                                left->uses.front().mode.bits == 32 && right->uses.front().mode.bits == 32) {
                                op.opcode = left->opcode == Opcode::Sext ? Opcode::Mulhs : Opcode::Mulhu;
                                op.uses = {left->uses.front(), right->uses.front()};
                                op.operands = {register_operand(op.uses[0]), register_operand(op.uses[1])};
                            }
                        }
                    }
                }
                for (const auto def : op.defs)
                    if (def.kind == machine::RegisterKind::Virtual) definitions[def.id] = &op;
            }
        }
    }
    for (auto& block : current_.blocks) {
        std::vector<machine::Instruction> code;
        code.reserve(block.instructions.size());
        std::unordered_set<const machine::Instruction*> fused_shifts;
        for (auto at = block.instructions.begin(); at != block.instructions.end(); ++at) {
            auto& op = *at;
            if (fused_shifts.contains(&op)) continue;
            const bool sign = op.opcode == Opcode::Mulhs;
            if ((!sign && op.opcode != Opcode::Mulhu) || op.patch ||
                op.defs.front().mode.bits != 32) {
                code.push_back(std::move(op));
                continue;
            }
            const auto constant = [&](machine::Register reg) -> std::optional<std::uint32_t> {
                return reg.kind == machine::RegisterKind::Virtual ? constants[reg.id] : std::nullopt;
            };
            auto input = op.uses[0];
            auto factor = constant(op.uses[1]);
            if (!factor) {
                factor = constant(input);
                if (factor) input = op.uses[1];
            }
            // The implicit form moves into EAX and out of EDX. The
            // widened form extends both operands in parallel, multiplies
            // in a chosen register and shifts down to the low dword.
            const auto fixed = sign ? Instruction::Imull : Instruction::Mull;
            const auto move = subtarget_.latency(Instruction::Movl);
            const auto wide_cost = subtarget_.latency(Instruction::Imulq) + move + 1;
            const auto fixed_cost = subtarget_.latency(fixed) + 2 * move;
            const bool immediate = factor &&
                (sign || *factor <= std::numeric_limits<std::int32_t>::max());
            // For size count the shortest encodings. With an imm8 the
            // widened form can save the materialized constant.
            const bool short_immediate = immediate &&
                (*factor <= 127 || (sign && *factor >= 0xffffff80U));
            const bool widen = options_.optimize_for == OptimizationGoal::Speed
                ? wide_cost <= fixed_cost
                : size && short_immediate && !sign;
            if (!widen) {
                code.push_back(std::move(op));
                continue;
            }
            auto target = op.defs.front();
            auto shift = block.instructions.end();
            if (reads[target.id] == 1) {
                shift = std::find_if(at + 1, block.instructions.end(), [&](const auto& use) {
                    return (use.opcode == Opcode::ShrUImm || use.opcode == Opcode::ShrSImm) &&
                        !use.patch && use.uses.front() == target && !defines_arithmetic_flags(use);
                });
            }
            std::uint64_t amount = 32;
            auto shift_opcode = Opcode::ShrUImm;
            if (shift != block.instructions.end()) {
                shift_opcode = decode_opcode(shift->opcode);
                amount += std::get<machine::ImmediateOperand>(shift->operands[1]).value % 32;
                target = shift->defs.front();
                fused_shifts.insert(&*shift);
            }

            const auto temp = [&] { return integer_temporary(machine::i64, op.location); };
            const auto emit = [&](Opcode opcode, machine::Register result,
                                  std::initializer_list<machine::Register> uses,
                                  std::optional<std::uint64_t> immediate_value = {}) {
                auto step = target_instruction(opcode, op.location);
                step.inline_site = op.inline_site;
                step.take_debug_place(op);
                step.defs = {result};
                step.uses = uses;
                for (auto reg : uses) step.operands.push_back(register_operand(reg));
                if (immediate_value) step.operands.push_back(immediate_operand(*immediate_value, 0, machine::i64, true));
                code.push_back(std::move(step));
            };
            const auto extended = temp();
            const auto product = temp();
            const auto high = temp();
            emit(sign ? Opcode::Sext : Opcode::Zext, extended, {input});
            if (immediate) {
                const auto multiplier = sign
                    ? static_cast<std::uint64_t>(static_cast<std::int32_t>(*factor)) : *factor;
                emit(Opcode::MulImm, product, {extended}, multiplier);
            } else {
                const auto multiplier = temp();
                if (factor) emit(Opcode::Constant, multiplier, {}, *factor);
                else emit(sign ? Opcode::Sext : Opcode::Zext, multiplier, {op.uses[1]});
                emit(Opcode::Mul, product, {extended, multiplier});
            }
            emit(shift_opcode, high, {product}, amount);
            emit(Opcode::Trunc, target, {high});
        }
        block.instructions = std::move(code);
    }
}

// In a subtraction from a zero-extended word the negative of
// the upper result is the subtrahend's high word plus the borrow.
// Keep that representation across further word subtractions if
// only the final negation observes it.
void MachineLowerer::combine_word_borrows() {
    auto reads = allocated_value_reads(current_);
    std::vector<bool> zero(reads.size()), inverted(reads.size());
    machine::for_each_instruction(current_, [&](const auto& op) {
        for (const auto r : op.live_across_call)
            if (r.kind == machine::RegisterKind::Virtual) ++reads[r.id];
        if (op.opcode == Opcode::Constant && !op.patch && op.defs.size() == 1 &&
            op.defs[0].kind == machine::RegisterKind::Virtual && op.defs[0].mode == machine::i64 &&
            std::get<machine::ImmediateOperand>(op.operands.front()).value == 0)
            zero[op.defs[0].id] = true;
    });
    for (auto& block : current_.blocks) {
        auto& code = block.instructions;
        for (std::size_t i = 0; i < code.size(); ++i) {
            auto& first = code[i];
            if (first.opcode != Opcode::PairSub || first.patch || first.uses.size() != 4 ||
                first.uses[1].kind != machine::RegisterKind::Virtual || !zero[first.uses[1].id]) continue;
            std::vector<std::size_t> chain{i};
            auto high = first.defs[1];
            for (auto j = i + 1; j < code.size() && j - i <= 12; ++j) {
                if (high.kind != machine::RegisterKind::Virtual || reads[high.id] != 1) break;
                auto& next = code[j];
                if (std::ranges::find(next.uses, high) == next.uses.end()) continue;
                if (next.patch) break;
                if (next.kind == machine::InstructionKind::Copy && next.defs.size() == 1 &&
                    next.uses.size() == 1 && next.defs[0].mode == machine::i64 &&
                    next.abi_copy_endpoints.empty()) {
                    chain.push_back(j);
                    high = next.defs[0];
                    continue;
                }
                if (next.opcode == Opcode::PairSub && next.uses.size() == 3 && next.uses[1] == high &&
                    std::holds_alternative<machine::ImmediateOperand>(next.operands[3]) &&
                    std::get<machine::ImmediateOperand>(next.operands[3]).value == 0) {
                    chain.push_back(j);
                    high = next.defs[1];
                    continue;
                }
                if (next.opcode != Opcode::Neg || next.defs.size() != 1 || next.defs[0].mode != machine::i64)
                    break;
                first.uses[1] = first.uses[3];
                first.operands[1] = first.operands[3];
                first.uses.pop_back();
                for (auto k : chain) {
                    auto& step = code[k];
                    if (step.kind == machine::InstructionKind::Copy) {
                        inverted[step.defs[0].id] = true;
                        continue;
                    }
                    step.opcode = Opcode::PairSubBorrow;
                    step.operands.pop_back();
                    inverted[step.defs[1].id] = true;
                }
                // a - b - c = a - (b + c). With no other use of
                // the intermediate low word, accumulate into b first
                // and leave a as the destination of the subtraction.
                if (chain.size() >= 2 && chain[1] == i + 1 &&
                    code[i + 1].opcode == Opcode::PairSubBorrow &&
                    code[i + 1].uses[0] == first.defs[0] && reads[first.defs[0].id] == 1) {
                    auto& sub = code[i + 1];
                    const auto a = first.uses[0];
                    inverted[first.defs[0].id] = true;
                    first.opcode = Opcode::PairAdd;
                    first.uses[0] = first.uses[2];
                    first.operands[0] = first.operands[2];
                    first.uses[2] = sub.uses[2];
                    first.operands[2] = sub.operands[2];
                    first.operands.push_back(immediate_operand(0, 0, machine::i64));
                    sub.uses[0] = a;
                    sub.operands[0] = register_operand(a);
                    sub.uses[2] = first.defs[0];
                    sub.operands[2] = register_operand(first.defs[0]);
                }
                next = integer_copy(next, next.defs[0], high, true);
                break;
            }
        }
    }
    native::discard_debug_values(current_, inverted);
}

void MachineLowerer::reuse_arithmetic_flags() {
    if (!options_.machine_combine) return;
    if (std::ranges::any_of(current_.blocks, [](const auto& block) {
        return std::ranges::any_of(block.instructions, [](const auto& op) {
            return op.opcode == Opcode::PairSub;
        });
    })) combine_word_borrows();
    const auto flag = machine::Register::physical_register(flags_storage,
                                                            machine::i64);
    const auto preserves = [](const machine::Instruction& value) {
        return value.kind == machine::InstructionKind::Target &&
            !value.patch && !value.has_side_effects &&
            value.defs.size() <= 1 &&
            (value.defs.empty() || value.defs.front().mode.bits <= 64) &&
            (value.opcode == Opcode::Reinterpret || value.opcode == Opcode::Trunc ||
             value.opcode == Opcode::Sext || value.opcode == Opcode::Zext ||
             value.opcode == Opcode::Expect);
    };
    for (auto& block : current_.blocks) {
        auto& code = block.instructions;
        const auto at = [&](std::size_t index) {
            return code.begin() + static_cast<std::ptrdiff_t>(index);
        };
        bool changed = true;
        while (changed) {
            changed = false;
            for (std::size_t c = 0; c < code.size() && !changed; ++c) {
                const auto& comparison = code[c];
                const bool fused = !comparison.condition_predicate.empty();
                const auto predicate = fused ? comparison.condition_predicate
                                             : comparison.opcode;
                if (!fused && !comparison.patch && comparison.uses.size() == 2 &&
                    (predicate == Opcode::CmpUlt || predicate == Opcode::CmpUgt)) {
                    const auto smaller = comparison.uses[predicate == Opcode::CmpUlt ? 0 : 1];
                    const auto larger = comparison.uses[predicate == Opcode::CmpUlt ? 1 : 0];
                    if (smaller.kind != machine::RegisterKind::Virtual ||
                        larger.kind != machine::RegisterKind::Virtual ||
                        (smaller.mode.bits != 32 && smaller.mode.bits != 64) ||
                        larger.mode != smaller.mode) continue;
                    for (auto p = c; p && c - p < 8;) {
                        auto& op = code[--p];
                        if (op.kind != machine::InstructionKind::Target || op.patch ||
                            (op.has_side_effects && !op.may_store) || defines_arithmetic_flags(op)) break;
                        if (op.defs.size() != 1 || op.uses.size() < 2 ||
                            op.defs.front().mode != smaller.mode) continue;
                        // Both sum < addend and minuend < subtrahend
                        // are the unsigned carry flag of the word op.
                        const bool sum = op.defs[0] == smaller &&
                            ((op.opcode == Opcode::Add && (op.uses[0] == larger || op.uses[1] == larger)) ||
                             (op.opcode == Opcode::AddMem && op.uses[0] == larger));
                        const bool diff = op.opcode == Opcode::Sub &&
                            op.uses[0] == smaller && op.uses[1] == larger;
                        if (!sum && !diff) continue;
                        std::rotate(at(p + 1), at(c), at(c + 1));
                        auto& test = code[p + 1];
                        test.opcode = Opcode::FlagsUlt;
                        test.uses = {flag};
                        test.operands = {register_operand(flag)};
                        op.clobbers.push_back(flag);
                        changed = true;
                        break;
                    }
                    continue;
                }
                if (!has_property(predicate, OpcodeProperty::Comparison) ||
                    !has_property(predicate, OpcodeProperty::Immediate) ||
                    has_property(predicate, OpcodeProperty::Floating) ||
                    has_property(predicate, OpcodeProperty::Vector) ||
                    comparison.uses.empty() || comparison.patch) continue;
                const auto input = comparison.uses.front();
                const auto bits = input.mode.bits;
                if (bits != 32 && bits != 64) continue;
                const auto literal = std::find_if(comparison.operands.begin(),
                    comparison.operands.end(), [](const auto& operand) {
                        return std::holds_alternative<machine::ImmediateOperand>(operand);
                    });
                if (literal == comparison.operands.end()) continue;
                const auto constant = std::get<machine::ImmediateOperand>(*literal);
                if (constant.high != 0) continue;
                const auto mask = bits == 64 ? ~std::uint64_t{0}
                                            : (std::uint64_t{1} << bits) - 1;
                const auto bound = constant.value & mask;
                const auto base = x86_64::base_opcode(predicate);
                const auto first = c > 8 ? c - 8 : 0;
                const auto last = std::min(code.size(), c + 9);
                for (auto p = first; p < last && !changed; ++p) {
                    if (p == c) continue;
                    const auto& arithmetic = code[p];
                    const auto operation = x86_64::base_opcode(arithmetic.opcode);
                    if (arithmetic.kind != machine::InstructionKind::Target ||
                        arithmetic.patch || arithmetic.has_side_effects ||
                        arithmetic.defs.size() != 1 || arithmetic.uses.empty() ||
                        arithmetic.defs.front().mode.bits != bits ||
                        arithmetic.uses.front().mode.bits != bits ||
                        (operation != Opcode::Add && operation != Opcode::Sub &&
                         operation != Opcode::And && operation != Opcode::Or &&
                         operation != Opcode::Xor)) continue;
                    machine::TargetOpcodeId selected;
                    if (input == arithmetic.uses.front() &&
                        arithmetic.opcode == Opcode::SubImm) {
                        const auto* amount = arithmetic.operands.size() >= 2
                            ? std::get_if<machine::ImmediateOperand>(&arithmetic.operands[1]) : nullptr;
                        if (!amount || amount->high != 0) continue;
                        auto threshold = bound;
                        auto condition = base;
                        // Strict/inclusive neighbors in the same signed or unsigned domain.
                        if ((amount->value & mask) != bound &&
                            (base == Opcode::CmpSgt || base == Opcode::CmpSle ||
                             base == Opcode::CmpUgt || base == Opcode::CmpUle)) {
                            const bool sign = base == Opcode::CmpSgt || base == Opcode::CmpSle;
                            const auto maximum = sign ? mask >> 1 : mask;
                            if (bound == maximum) continue;
                            threshold = (bound + 1) & mask;
                            condition = base == Opcode::CmpSgt ? Opcode::CmpSge :
                                base == Opcode::CmpSle ? Opcode::CmpSlt :
                                base == Opcode::CmpUgt ? Opcode::CmpUge : Opcode::CmpUlt;
                        }
                        if (bound == 0 && (amount->value & mask) == 1 &&
                            (base == Opcode::CmpEq || base == Opcode::CmpNe)) {
                            threshold = 1;
                            condition = base == Opcode::CmpEq ? Opcode::CmpUlt : Opcode::CmpUge;
                        }
                        if ((amount->value & mask) != threshold) continue;
                        switch (decode_opcode(condition)) {
                        case Opcode::CmpEq: selected = Opcode::FlagsEq; break;
                        case Opcode::CmpNe: selected = Opcode::FlagsNe; break;
                        case Opcode::CmpSle: selected = Opcode::FlagsSle; break;
                        case Opcode::CmpSgt: selected = Opcode::FlagsSgt; break;
                        case Opcode::CmpUle: selected = Opcode::FlagsUle; break;
                        case Opcode::CmpUgt: selected = Opcode::FlagsUgt; break;
                        case Opcode::CmpSlt: selected = Opcode::FlagsSlt; break;
                        case Opcode::CmpSge: selected = Opcode::FlagsSge; break;
                        case Opcode::CmpUlt: selected = Opcode::FlagsUlt; break;
                        case Opcode::CmpUge: selected = Opcode::FlagsUge; break;
                        default: break;
                        }
                    } else if (input == arithmetic.defs.front() && bound == 0) {
                        const bool logical = operation == Opcode::And ||
                            operation == Opcode::Or || operation == Opcode::Xor;
                        // ANDQ masks that fit u32 emit as ANDL. Its SF is
                        // bit 31, whereas a 64-bit comparison reads bit 63.
                        const auto* mask_operand = arithmetic.opcode == Opcode::AndImm &&
                                arithmetic.operands.size() >= 2
                            ? std::get_if<machine::ImmediateOperand>(&arithmetic.operands[1]) : nullptr;
                        if (bits == 64 && mask_operand && mask_operand->high == 0 &&
                            mask_operand->value > 0x7fffffffULL &&
                            mask_operand->value <= 0xffffffffULL &&
                            (base == Opcode::CmpSlt || base == Opcode::CmpSge ||
                             base == Opcode::CmpSgt || base == Opcode::CmpSle)) continue;
                        switch (decode_opcode(base)) {
                        case Opcode::CmpEq:
                        case Opcode::CmpUle: selected = Opcode::FlagsEq; break;
                        case Opcode::CmpNe:
                        case Opcode::CmpUgt: selected = Opcode::FlagsNe; break;
                        case Opcode::CmpSlt: selected = Opcode::FlagsSign; break;
                        case Opcode::CmpSge: selected = Opcode::FlagsNotSign; break;
                        case Opcode::CmpSle: if (logical) selected = Opcode::FlagsSle; break;
                        case Opcode::CmpSgt: if (logical) selected = Opcode::FlagsSgt; break;
                        default: break;
                        }
                    }
                    if (selected.empty()) continue;
                    auto consumer = c;
                    auto producer = p;
                    if (p > c) {
                        // The immediate update reads only the comparison's old input.
                        // Hoisting a second time could separate an
                        // existing flag reader from its producer.
                        if (defines_arithmetic_flags(arithmetic) || arithmetic.uses.size() != 1 ||
                            std::any_of(at(c + 1), at(p),
                                [](const auto& value) {
                                    return value.kind != machine::InstructionKind::Target ||
                                        value.patch || value.has_side_effects ||
                                        !value.clobbers.empty();
                                })) continue;
                        std::rotate(at(c), at(p), at(p + 1));
                        producer = c;
                        consumer = c + 1;
                    } else if (!fused) {
                        std::rotate(at(p + 1), at(c),
                                    at(c + 1));
                        consumer = p + 1;
                    } else if (!std::all_of(at(p + 1),
                                           at(c), preserves)) {
                        // Sink the producer to the branch when nothing
                        // between them reads its result, its flags, or
                        // memory it could miss.
                        const auto result = arithmetic.defs.front();
                        const auto reads = [](const machine::Instruction& value,
                                              machine::Register reg) {
                            return std::find(value.uses.begin(), value.uses.end(),
                                             reg) != value.uses.end();
                        };
                        if (arithmetic.may_load ||
                            std::find(arithmetic.clobbers.begin(),
                                      arithmetic.clobbers.end(),
                                      flag) != arithmetic.clobbers.end() ||
                            std::any_of(at(p + 1), at(c), [&](const auto& value) {
                                return value.kind != machine::InstructionKind::Target ||
                                    value.patch || value.has_side_effects ||
                                    value.may_store || reads(value, result) ||
                                    reads(value, flag);
                            })) continue;
                        std::rotate(at(p), at(p + 1), at(c));
                        producer = c - 1;
                    }
                    auto& use = code[consumer];
                    if (fused) use.condition_predicate = selected;
                    else use.opcode = selected;
                    use.uses.front() = flag;
                    // Only the compared operand reads the flags; a
                    // select's arms may name the same register.
                    for (auto& operand : use.operands) {
                        if (auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                            reg && reg->value == input) {
                            reg->value = flag;
                            break;
                        }
                    }
                    // Force a flag-setting encoding: LEA and INC/DEC cannot
                    // supply the full SUB flag set, in particular CF.
                    code[producer].clobbers.push_back(flag);
                    changed = true;
                }
            }
        }
    }
}

// A copy into the register that already holds its source emits nothing.
void MachineLowerer::eliminate_identity_copies() {
    // LEA reads both operands without overwriting them. An adjacent
    // fixed-register capture consumed only by this sum can stay in its
    // incoming register until the read, even if the caller keeps it.
    const bool capture_sums = options_.peephole2 && options_.optimize_for == OptimizationGoal::Speed &&
        subtarget_.has_instruction(Instruction::Leaq) &&
        subtarget_.latency(Instruction::Leaq) <= subtarget_.latency(Instruction::Addq) +
                                                 subtarget_.latency(Instruction::Movq);
    std::optional<std::vector<unsigned>> capture_reads;
    // Without its definition a result would look live from the entry on.
    // Variables that hold it hold the value it equals instead.
    std::unordered_map<std::uint32_t, std::optional<machine::Register>> equal;
    for (auto& block : current_.blocks) {
        for (std::size_t i = 1; capture_sums && i < block.instructions.size(); ++i) {
            const auto& copy = block.instructions[i - 1];
            const auto& sum = block.instructions[i];
            if (copy.kind != machine::InstructionKind::Copy || copy.defs.size() != 1 ||
                copy.uses.size() != 1 || copy.patch || copy.has_side_effects || !copy.clobbers.empty() ||
                sum.opcode != Opcode::Add || sum.defs.size() != 1 || sum.uses.size() != 2 ||
                !sum.ties.empty() || sum.patch || !sum.clobbers.empty() || defines_arithmetic_flags(sum)) continue;
            const auto value = copy.defs.front();
            const auto incoming = copy.uses.front();
            if (value.kind != machine::RegisterKind::Virtual || incoming.kind != machine::RegisterKind::Physical ||
                value.mode != machine::i64 || incoming.mode != value.mode ||
                sum.defs.front().mode != value.mode || (sum.uses[0] != value && sum.uses[1] != value)) continue;
            const auto* reg = canonical_storage_view({incoming.id});
            const auto dest = register_unit(current_, sum.defs.front());
            const auto other = register_unit(current_, sum.uses[sum.uses[0] == value ? 1 : 0]);
            if (!reg || reg->register_class != RegisterClass::integer || reg->storage_name == "rsp" ||
                !dest || !other || other == dest || incoming.id == *dest ||
                register_unit(current_, value) != dest) continue;
            if (!capture_reads) capture_reads = allocated_value_reads(current_);
            if ((*capture_reads)[value.id] == 1)
                current_.virtual_register_assignments[value.id] = machine::PhysicalRegisterId{incoming.id};
        }
        const auto redundant = [&](const machine::Instruction& value) {
            if (value.defs.size() != 1 || value.uses.size() != 1 ||
                value.uses.front().kind == machine::RegisterKind::Physical) return false;
            const auto result = value.defs.front();
            const auto input = value.uses.front();
            if (value.kind == machine::InstructionKind::Copy)
                return same_storage(current_, result, input);
            if (value.opcode != Opcode::AndImm || result.kind != machine::RegisterKind::Virtual ||
                value.operands.size() != 2 || value.patch || value.has_side_effects ||
                value.may_load || value.may_store || value.may_trap ||
                !value.clobbers.empty()) return false;
            const auto proof = implied_masks_.find(result.id);
            if (proof == implied_masks_.end() || proof->second.input != input) return false;
            const auto* mask = std::get_if<machine::ImmediateOperand>(&value.operands[1]);
            return mask && mask->value == proof->second.bits && register_unit(current_, input) &&
                   same_storage(current_, result, input);
        };
        std::erase_if(block.instructions, [&](const machine::Instruction& value) {
            if (!redundant(value)) return false;
            if (!current_.debug_states.empty() && value.defs.front().kind == machine::RegisterKind::Virtual &&
                !equal.emplace(value.defs.front().id, value.uses.front()).second)
                equal[value.defs.front().id].reset();
            return true;
        });
    }
    if (equal.empty()) return;
    // A result that another definition writes too keeps its name.
    for (const auto& block : current_.blocks)
        for (const auto& instruction : block.instructions)
            for (const auto def : instruction.defs)
                if (def.kind == machine::RegisterKind::Virtual) equal.erase(def.id);
    for (auto& state : current_.debug_states) {
        for (auto& binding : state) {
            while (binding.value && binding.value->kind == machine::RegisterKind::Virtual) {
                const auto same = equal.find(binding.value->id);
                if (same == equal.end() || !same->second || same->second->mode != binding.value->mode) break;
                binding.value = same->second;
            }
        }
    }
}

void MachineLowerer::fold_phi_flag_branches() {
    if (!options_.machine_combine || !options_.compare_branch_fusion) return;
    const CopyLocations locations(current_);
    const auto phi = [](const machine::Instruction& value) {
        return value.opcode == Opcode::Phi || value.opcode == Opcode::Fphi ||
               value.opcode == Opcode::Vphi;
    };
    const auto uses = allocated_value_reads(current_);

    auto live = native::unit_liveness(current_, flags_storage.value + 1, phi_instruction, true, {}, true);
    bool changed = false;
    for (auto& tested : current_.blocks) {
        if (tested.predecessors.size() < 2 || tested.instructions.empty() ||
            std::any_of(current_.labels.begin(), current_.labels.end(), [&](const auto& label) {
                return label.block == tested.id;
            }) || !std::all_of(tested.instructions.begin(), tested.instructions.end() - 1, phi)) continue;
        const auto test = tested.instructions.back();
        if (std::find(tested.successors.begin(), tested.successors.end(), tested.id) !=
                tested.successors.end()) continue;
        const bool zero_test = (test.condition_predicate == Opcode::CmpNeImm ||
            test.condition_predicate == Opcode::CmpEqImm) && test.operands.size() == 4 &&
            std::holds_alternative<machine::ImmediateOperand>(test.operands.back()) &&
            !std::get<machine::ImmediateOperand>(test.operands.back()).value &&
            !std::get<machine::ImmediateOperand>(test.operands.back()).high;
        if (test.kind != machine::InstructionKind::ConditionalBranch || tested.successors.size() != 2 ||
            tested.successors.front() == tested.successors.back() ||
            (!test.condition_predicate.empty() && !zero_test) || test.uses.size() != 1 ||
            !test.uses.front().mode.bits || test.uses.front().mode.bits > 64 || test.patch ||
            test.uses.front().kind != machine::RegisterKind::Virtual ||
            uses[test.uses.front().id] != 1) continue;
        if (const auto unit = register_unit(current_, test.uses.front());
            unit && live.blocks[live.index(tested.id)].out.contains(*unit)) continue;
        const auto condition_phi = std::find_if(tested.instructions.begin(), tested.instructions.end() - 1,
            [&](const auto& value) { return value.defs.front() == test.uses.front(); });
        if (condition_phi == tested.instructions.end() - 1) continue;
        const auto predecessors = tested.predecessors;
        for (const auto from : predecessors) {
            if (tested.predecessors.size() < 2 || from == tested.id) continue;
            auto& source = current_.blocks[from.value];
            if (source.instructions.empty() || source.successors != std::vector{tested.id} ||
                source.instructions.back().kind != machine::InstructionKind::Branch ||
                source.instructions.back().patch) continue;
            std::unordered_map<std::uint32_t, machine::Register> incoming;
            bool free = true;
            for (const auto& value : tested.instructions) {
                if (!phi(value)) continue;
                for (std::size_t i = 0; i + 1 < value.operands.size(); i += 2) {
                    if (std::get<machine::BlockOperand>(value.operands[i]).target != from) continue;
                    const auto passed = std::get<machine::RegisterOperand>(value.operands[i + 1]).value;
                    incoming.emplace(value.defs.front().id, passed);
                    if (value.defs.front() != test.uses.front() &&
                        locations(value.defs.front()) != locations(passed)) free = false;
                }
            }
            const auto condition = incoming.find(test.uses.front().id);
            if (!free || condition == incoming.end() || condition->second.mode != test.uses.front().mode ||
                condition->second.kind != machine::RegisterKind::Virtual ||
                uses[condition->second.id] != 1) continue;
            const auto definition = std::find_if(source.instructions.begin(), source.instructions.end() - 1,
                [&](const auto& value) {
                    if (value.kind != machine::InstructionKind::Target || value.patch ||
                        value.may_store || value.may_load || value.has_side_effects || value.may_trap ||
                        value.defs.size() != 1 || value.defs.front() != condition->second) return false;
                    if (!flags_condition(value.opcode).empty() || value.opcode == Opcode::Constant) return true;
                    const auto base = binary_base_opcode(value.opcode);
                    return value.operands.size() == 2 && !value.uses.empty() &&
                        value.uses.front().mode.bits <= 64 &&
                        (has_property(base, OpcodeProperty::Comparison) || has_property(base, OpcodeProperty::Test)) &&
                        !has_property(base, OpcodeProperty::Floating) && !has_property(base, OpcodeProperty::Vector);
                });
            if (definition == source.instructions.end() - 1 ||
                definition + 1 != source.instructions.end() - 1) continue;
            if (const auto unit = register_unit(current_, condition->second);
                unit && edge_reads_unit(current_, live, from, tested, *unit, &*condition_phi)) continue;
            auto branch = test;
            source.successors = tested.successors;
            const bool inverted = test.condition_predicate == Opcode::CmpEqImm;
            if (definition->opcode == Opcode::Constant) {
                const auto literal = std::get<machine::ImmediateOperand>(definition->operands.front());
                const auto bits = condition->second.mode.bits;
                const bool nonzero = (literal.value & (UINT64_MAX >> (64 - bits))) != 0;
                const auto to = tested.successors[nonzero != inverted ? 0 : 1];
                source.successors = {to};
                branch = source.instructions.back();
                branch.operands = {machine::BlockOperand{to}};
            } else {
                if (inverted) std::swap(source.successors[0], source.successors[1]);
                branch.condition_predicate = definition->opcode;
                branch.uses = definition->uses;
                branch.operands = {register_operand(branch.uses.front()),
                    machine::BlockOperand{source.successors[0]}, machine::BlockOperand{source.successors[1]}};
                if (definition->operands.size() == 2) branch.operands.push_back(definition->operands.back());
                branch.clobbers = definition->clobbers;
            }
            if (!current_.debug_states.empty()) {
                std::vector<bool> removed(current_.virtual_registers.size());
                for (const auto reg : {condition->second, test.uses.front()}) {
                    removed[reg.id] = true;
                    // A debug-only PHI can give the same unit another
                    // name on any successor, including a loop header.
                    if (const auto unit = register_unit(current_, reg))
                        for (const auto& block : current_.blocks)
                            for (const auto& op : block.instructions)
                                if (phi(op) && register_unit(current_, op.defs.front()) == unit)
                                    removed[op.defs.front().id] = true;
                }
                native::discard_debug_values(current_, removed);
            }
            source.instructions.back() = std::move(branch);
            source.instructions.erase(definition);
            const auto rename = [&](machine::Register reg) {
                const auto found = incoming.find(reg.id);
                return reg.kind == machine::RegisterKind::Virtual && found != incoming.end()
                    ? found->second : reg;
            };
            for (const auto to : source.successors) {
                auto& target = current_.blocks[to.value];
                target.predecessors.push_back(from);
                for (auto& value : target.instructions) {
                    if (!phi(value)) continue;
                    for (std::size_t i = 0; i + 1 < value.operands.size(); i += 2) {
                        if (std::get<machine::BlockOperand>(value.operands[i]).target != tested.id) continue;
                        const auto passed = rename(std::get<machine::RegisterOperand>(value.operands[i + 1]).value);
                        value.operands.push_back(machine::BlockOperand{from});
                        value.operands.push_back(register_operand(passed));
                        value.uses.push_back(passed);
                        break;
                    }
                }
            }
            std::erase(tested.predecessors, from);
            for (auto& value : tested.instructions) {
                if (!phi(value)) continue;
                for (std::size_t i = 0; i + 1 < value.operands.size(); i += 2) {
                    if (std::get<machine::BlockOperand>(value.operands[i]).target != from) continue;
                    const auto at = value.operands.begin() + static_cast<std::ptrdiff_t>(i);
                    value.operands.erase(at, at + 2);
                    value.uses.erase(value.uses.begin() + static_cast<std::ptrdiff_t>(i / 2));
                    break;
                }
            }
            changed = true;
            live = native::unit_liveness(current_, flags_storage.value + 1, phi_instruction, true, {}, true);
        }
    }
    if (changed) schedule_block_layout();
}

} // namespace cross::x86_64
