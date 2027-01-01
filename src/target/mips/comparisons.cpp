// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine.hpp"
#include "target/mips/machine_description.hpp"
#include "target/mips/machine_lowerer.hpp"
#include "target/mips/select_operations.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace cross::mips {

namespace detail {

// A floating select whose boolean is the only use of a comparison of
// values as wide as the selected ones in its block emits that comparison
// itself and selects on the condition code with MOVT.fmt or MOVF.fmt.
bool MachineLowerer::fuse_compare_selects(machine::Function& function) {
    if (!options_.compare_select_fusion) return false;
    std::vector<unsigned> uses(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    bool changed = false;
    for (auto& block : function.blocks) {
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            auto& selection = block.instructions[index];
            if (decode_opcode(selection.opcode) != Opcode::Fselect ||
                !selection.condition_predicate.empty() ||
                selection.uses.size() != 3 ||
                selection.defs.size() != 1) {
                continue;
            }
            const auto condition = selection.uses.front();
            const auto bits = selection.defs.front().mode.bits;
            if (condition.kind != machine::RegisterKind::Virtual ||
                condition.id >= uses.size() || uses[condition.id] != 1 ||
                conditional_select_instructions(subtarget_, {bits, true, true})
                    .empty()) {
                continue;
            }
            const auto found = std::find_if(
                block.instructions.begin(),
                block.instructions.begin() +
                    static_cast<std::ptrdiff_t>(index),
                [&](const machine::Instruction& candidate) {
                    return candidate.defs.size() == 1 &&
                           candidate.defs.front() == condition;
                });
            if (found == block.instructions.begin() +
                             static_cast<std::ptrdiff_t>(index) ||
                found->kind != machine::InstructionKind::Target ||
                found->uses.size() != 2 || found->patch ||
                found->uses.front().mode.bits != bits) {
                continue;
            }
            const auto opcode = decode_opcode(found->opcode);
            if (opcode < Opcode::FcmpEq || opcode > Opcode::FcmpGe) {
                continue;
            }
            selection.condition_predicate = found->opcode;
            const auto truth = selection.uses[1];
            const auto falsity = selection.uses[2];
            selection.uses = found->uses;
            selection.uses.push_back(truth);
            selection.uses.push_back(falsity);
            selection.operands.clear();
            for (const auto use : selection.uses) {
                selection.operands.push_back(register_operand(use));
            }
            block.instructions.erase(found);
            --index;
            changed = true;
        }
    }
    return changed;
}

// A select tests its condition against zero, so a condition that only
// compares an integer with zero for selects gives way to the integer:
// `x != 0 ? a : b` selects on x (MOVN tests x itself), and `x == 0`
// selects on x with its arms swapped.
bool MachineLowerer::fold_select_zero_tests(machine::Function& function) {
    if (!options_.machine_combine || naked_) return false;
    const auto count = function.virtual_registers.size();
    const bool mips3 = subtarget_.has_feature(Feature::Mips3);
    std::vector<const machine::Instruction*> definitions(count);
    std::vector<unsigned> uses(count);
    std::vector<bool> select_only(count, true);
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
            for (std::size_t index = 0; index < instruction.uses.size();
                 ++index) {
                const auto use = instruction.uses[index];
                if (use.kind != machine::RegisterKind::Virtual ||
                    use.id >= count) {
                    continue;
                }
                ++uses[use.id];
                if (index != 0 || instruction.opcode != Opcode::Select ||
                    !instruction.condition_predicate.empty() ||
                    instruction.uses.size() != 3) {
                    select_only[use.id] = false;
                }
            }
            for (const auto live : instruction.live_across_call) {
                if (live.kind == machine::RegisterKind::Virtual &&
                    live.id < count) {
                    select_only[live.id] = false;
                }
            }
        }
    }
    // SLT states no complement, and equality of two values is one more
    // word after their difference. A condition that only selects read can
    // be the opposite or the difference, with their arms exchanged.
    bool changed = false;
    std::vector<bool> opposite(count);
    std::vector<std::optional<machine::Register>> difference(count);
    for (auto& block : function.blocks) {
        for (auto& test : block.instructions) {
            if (test.kind != machine::InstructionKind::Target || test.patch || test.defs.size() != 1) continue;
            const auto condition = test.defs.front();
            if (condition.kind != machine::RegisterKind::Virtual || condition.id >= count ||
                !select_only[condition.id] || !uses[condition.id]) continue;
            const auto opcode = decode_opcode(test.opcode);
            const auto* right = test.operands.size() == 2
                ? std::get_if<machine::ImmediateOperand>(&test.operands[1]) : nullptr;
            if ((opcode == Opcode::CmpEq || opcode == Opcode::CmpNe) && test.uses.size() == 2 &&
                test.uses.front().mode.bits == (mips3 ? 64U : 32U)) {
                const auto result = create_integer_temporary(function, test.uses.front().mode, test.location, "difference");
                test.opcode = Opcode::Xor;
                test.defs.front() = result;
                difference[condition.id] = result;
                opposite[condition.id] = opcode == Opcode::CmpEq;
                changed = true;
                continue;
            }
            if (opcode < Opcode::CmpSlt || opcode > Opcode::CmpUge) continue;
            bool complement = opcode == Opcode::CmpSle || opcode == Opcode::CmpUle ||
                              opcode == Opcode::CmpSge || opcode == Opcode::CmpUge;
            if (right) {
                const auto form = compare_immediate(opcode, right->value, test.uses.front().mode.bits);
                complement = form && form->complement;
            }
            if (!complement) continue;
            test.opcode = negated_comparison(opcode);
            opposite[condition.id] = true;
            changed = true;
        }
    }
    // The integer a condition compares with zero, and whether the
    // condition holds when the integer is zero.
    const auto zero_test = [&](machine::Register condition)
        -> std::optional<std::pair<machine::Register, bool>> {
        if (condition.kind != machine::RegisterKind::Virtual ||
            condition.id >= count || !select_only[condition.id] ||
            uses[condition.id] == 0 || !definitions[condition.id]) {
            return std::nullopt;
        }
        const auto& test = *definitions[condition.id];
        if (test.kind != machine::InstructionKind::Target ||
            test.defs.size() != 1 || test.uses.size() != 1 || test.patch) {
            return std::nullopt;
        }
        const auto subject = test.uses.front();
        if (subject.kind != machine::RegisterKind::Virtual ||
            subject.id >= count ||
            function.virtual_register_classes[subject.id] !=
                machine::VirtualRegisterClass::Integer ||
            subject.mode.bits > (mips3 ? 64U : 32U)) {
            return std::nullopt;
        }
        const auto opcode = decode_opcode(test.opcode);
        if (opcode == Opcode::Iszero) return std::pair{subject, true};
        const auto* right = test.operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&test.operands[1])
            : nullptr;
        if (!right || right->value != 0 || right->high != 0) {
            return std::nullopt;
        }
        if (opcode == Opcode::CmpNe || opcode == Opcode::CmpUgt) {
            return std::pair{subject, false};
        }
        if (opcode == Opcode::CmpEq || opcode == Opcode::CmpUle) {
            return std::pair{subject, true};
        }
        return std::nullopt;
    };
    for (auto& block : function.blocks) {
        for (auto& selection : block.instructions) {
            if (selection.kind != machine::InstructionKind::Target ||
                selection.opcode != Opcode::Select ||
                !selection.condition_predicate.empty() ||
                selection.uses.size() != 3 ||
                selection.operands.size() != 3) {
                continue;
            }
            const auto condition = selection.uses.front();
            if (condition.kind == machine::RegisterKind::Virtual && condition.id < count) {
                if (opposite[condition.id]) {
                    std::swap(selection.uses[1], selection.uses[2]);
                    std::swap(selection.operands[1], selection.operands[2]);
                }
                if (difference[condition.id]) {
                    selection.uses.front() = *difference[condition.id];
                    selection.operands.front() = register_operand(*difference[condition.id]);
                    continue;
                }
            }
            const auto test = zero_test(condition);
            if (!test) continue;
            selection.uses.front() = test->first;
            selection.operands.front() = register_operand(test->first);
            if (test->second) {
                std::swap(selection.uses[1], selection.uses[2]);
                std::swap(selection.operands[1], selection.operands[2]);
            }
            changed = true;
        }
    }
    return changed;
}

// Without a conditional move the emitter branches around a select.
// Arithmetic replaces the select where it costs no more than that
// branch, its delay slot, and the moves on its edges, by the -mtune
// latencies or, at size goals, by instruction counts: an absolute value
// is SRA, XOR, and SUBU, which also replaces a conditional select that
// costs more with the negation and comparison it frees; a select
// against zero ANDs with the negated condition or the condition minus
// one; any other is f ^ ((t ^ f) & -c). Selects of one condition in a
// block share -c, as they share a branch.
bool MachineLowerer::expand_selects(machine::Function& function) {
    if (!options_.machine_combine || !options_.register_allocation ||
        naked_) {
        return false;
    }
    using I = Instruction;
    const auto count = function.virtual_registers.size();
    std::vector<const machine::Instruction*> definitions(count);
    std::vector<unsigned> uses(count);
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            for (const auto definition : instruction.defs) {
                if (definition.kind == machine::RegisterKind::Virtual &&
                    definition.id < count) {
                    definitions[definition.id] = &instruction;
                }
            }
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < count) {
                    ++uses[use.id];
                }
            }
            for (const auto& operand : instruction.operands) {
                const auto* reg =
                    std::get_if<machine::RegisterOperand>(&operand);
                if (reg && phi_instruction(instruction) &&
                    reg->value.kind == machine::RegisterKind::Virtual &&
                    reg->value.id < count) {
                    ++uses[reg->value.id];
                }
            }
        }
    }
    const auto defined_by = [&](machine::Register value)
        -> const machine::Instruction* {
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= count || !definitions[value.id] ||
            definitions[value.id]->kind !=
                machine::InstructionKind::Target ||
            definitions[value.id]->patch) {
            return nullptr;
        }
        return definitions[value.id];
    };
    const auto zero = [&](machine::Register value) {
        const auto* definition = defined_by(value);
        const auto* immediate = definition &&
                decode_opcode(definition->opcode) == Opcode::Constant &&
                !definition->operands.empty()
            ? std::get_if<machine::ImmediateOperand>(
                  &definition->operands.front())
            : nullptr;
        return immediate && immediate->value == 0 && immediate->high == 0;
    };
    // The value whose absolute value a select chooses: c ? -x : x where
    // c is x < 0 or x <= 0, or c ? x : -x where c is x > 0 or x >= 0.
    const auto absolute_source = [&](const machine::Instruction& select)
        -> std::optional<machine::Register> {
        const auto bits = select.defs.front().mode.bits;
        const auto* test = defined_by(select.uses[0]);
        if ((bits != 32 && bits != 64) || !test ||
            test->defs.size() != 1) {
            return std::nullopt;
        }
        auto opcode = decode_opcode(test->opcode);
        std::optional<machine::Register> subject;
        if (test->uses.size() == 1 && test->operands.size() == 2) {
            const auto* immediate =
                std::get_if<machine::ImmediateOperand>(&test->operands[1]);
            if (immediate && immediate->value == 0 &&
                immediate->high == 0) {
                subject = test->uses[0];
            }
        } else if (test->uses.size() == 2 && zero(test->uses[1])) {
            subject = test->uses[0];
        } else if (test->uses.size() == 2 && zero(test->uses[0])) {
            subject = test->uses[1];
            opcode = decode_opcode(swapped_comparison(opcode));
        }
        if (!subject || opcode < Opcode::CmpSlt ||
            opcode > Opcode::CmpSge || subject->mode.bits != bits) {
            return std::nullopt;
        }
        const bool negated_on_truth =
            opcode == Opcode::CmpSlt || opcode == Opcode::CmpSle;
        const auto* negation =
            defined_by(select.uses[negated_on_truth ? 1 : 2]);
        if (select.uses[negated_on_truth ? 2 : 1] != *subject ||
            !negation || decode_opcode(negation->opcode) != Opcode::Neg ||
            negation->uses.size() != 1 ||
            negation->uses.front() != *subject) {
            return std::nullopt;
        }
        return subject;
    };
    const auto boolean = [&](machine::Register value) {
        const auto* definition = defined_by(value);
        if (!definition) return false;
        const auto opcode = decode_opcode(definition->opcode);
        return opcode == Opcode::Iszero || opcode == Opcode::Fiszero ||
            (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge) ||
            (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe);
    };
    // Whether a condition compares an integer with zero.
    const auto zero_test = [&](machine::Register value) {
        const auto* test = defined_by(value);
        if (!test || test->defs.size() != 1) return false;
        const auto opcode = decode_opcode(test->opcode);
        if (opcode == Opcode::Iszero) return test->uses.size() == 1;
        if (opcode != Opcode::CmpEq && opcode != Opcode::CmpNe &&
            opcode != Opcode::CmpUgt && opcode != Opcode::CmpUle) {
            return false;
        }
        const auto* immediate = test->operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&test->operands[1])
            : nullptr;
        return test->uses.size() == 1 && immediate &&
            immediate->value == 0 && immediate->high == 0;
    };
    const bool speed = options_.optimize_for == OptimizationGoal::Speed;
    const auto cost = [&](I instruction) {
        return speed ? subtarget_.latency(instruction) : 1U;
    };
    // Whether the replaced selects are all that read a value, which
    // then goes away.
    const auto freed_by = [&](machine::Register value, unsigned readers) {
        return value.kind == machine::RegisterKind::Virtual &&
            value.id < count && uses[value.id] == readers;
    };
    const auto freed = [&](machine::Register value) {
        return freed_by(value, 1);
    };
    const auto absolute_cost = [&](unsigned bits) {
        return bits > 32
            ? cost(I::Dsra32) + cost(I::Xor) + cost(I::Dsubu)
            : cost(I::Sra) + cost(I::Xor) + cost(I::Subu);
    };
    const auto absolute_credit = [&](const machine::Instruction& select,
                                     machine::Register subject) {
        const auto negated = select.uses[1] == subject ? select.uses[2]
                                                       : select.uses[1];
        return (freed(negated) ? cost(subject.mode.bits > 32 ? I::Dsubu
                                                             : I::Subu)
                               : 0U) +
            (freed(select.uses[0]) ? cost(I::Slt) : 0U);
    };

    enum class Form : std::uint8_t { Absolute, Masked, KeepTruth, KeepFalsity };
    struct Candidate {
        std::size_t index{};
        Form form{};
        std::optional<machine::Register> subject;
    };
    // Every block is decided before any is rewritten, which moves the
    // instructions that `definitions` points to.
    std::vector<std::vector<Candidate>> decided(function.blocks.size());
    for (std::size_t number = 0; number < function.blocks.size();
         ++number) {
        const auto& block = function.blocks[number];
        // The selects of each condition that the emitter would branch
        // around, and the absolute values a conditional select costs
        // more than.
        std::vector<std::pair<machine::Register, std::vector<Candidate>>>
            groups;
        std::vector<Candidate> expanded;
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            const auto& select = block.instructions[index];
            if (select.kind != machine::InstructionKind::Target ||
                decode_opcode(select.opcode) != Opcode::Select ||
                !select.condition_predicate.empty() ||
                select.uses.size() != 3 || select.defs.size() != 1 ||
                select.operands.size() != 3 ||
                select.defs.front().kind !=
                    machine::RegisterKind::Virtual ||
                function.virtual_register_classes[
                    select.defs.front().id] !=
                    machine::VirtualRegisterClass::Integer) {
                continue;
            }
            const auto bits = select.defs.front().mode.bits;
            const auto subject = absolute_source(select);
            if (mips::selects_integer_without_branch(subtarget_, bits)) {
                unsigned selected{};
                for (const auto instruction :
                     conditional_select_instructions(
                         subtarget_, {bits, false, false})) {
                    selected += speed ? subtarget_.latency(instruction)
                                      : 1U;
                }
                if (subject && absolute_cost(bits) <
                                   selected +
                                       absolute_credit(select, *subject)) {
                    expanded.push_back({index, Form::Absolute, subject});
                }
                continue;
            }
            if (bits > (subtarget_.has_feature(Feature::Mips3) ? 64U
                                                               : 32U) ||
                select.uses[0].mode.bits > 8) {
                continue;
            }
            Candidate candidate{index, Form::Masked, subject};
            if (subject) candidate.form = Form::Absolute;
            else if (zero(select.uses[2])) candidate.form = Form::KeepTruth;
            else if (zero(select.uses[1])) candidate.form = Form::KeepFalsity;
            const auto group = std::find_if(
                groups.begin(), groups.end(), [&](const auto& entry) {
                    return entry.first == select.uses[0];
                });
            if (group == groups.end()) {
                groups.push_back({select.uses[0], {candidate}});
            } else {
                group->second.push_back(candidate);
            }
        }
        for (const auto& [condition, members] : groups) {
            // Twice each cost: at speed, a path runs its edge's moves
            // and half the paths the jump over the other edge; at size,
            // both edges' moves and the jump count.
            const auto moves = static_cast<unsigned>(members.size());
            unsigned branch = speed
                ? 2 * (cost(I::Beq) + cost(I::Nop) +
                       moves * cost(I::Move)) +
                      cost(I::B) + cost(I::Nop)
                : 2 * (4 + 2 * moves);
            unsigned arithmetic = 0;
            bool negated = false;
            bool decremented = false;
            for (const auto& member : members) {
                const auto& select = block.instructions[member.index];
                switch (member.form) {
                case Form::Absolute:
                    arithmetic += 2 * absolute_cost(
                        select.defs.front().mode.bits);
                    branch += 2 * absolute_credit(select, *member.subject);
                    break;
                case Form::Masked:
                    arithmetic += 2 * (2 * cost(I::Xor) + cost(I::And));
                    negated = true;
                    break;
                case Form::KeepTruth:
                    arithmetic += 2 * cost(I::And);
                    negated = true;
                    break;
                case Form::KeepFalsity:
                    arithmetic += 2 * cost(I::And);
                    decremented = true;
                    break;
                }
            }
            if (negated || decremented) {
                // A comparison read only here gives its 0 or 1 as a
                // word; anything else is masked to it. The branch tests
                // an integer that the condition only compares with zero
                // itself (fold_select_zero_tests).
                if (!boolean(condition) || !freed_by(condition, moves)) {
                    arithmetic += 2 * cost(I::Andi);
                } else if (zero_test(condition)) {
                    arithmetic += 2 * cost(I::Sltu);
                }
                if (negated) arithmetic += 2 * cost(I::Subu);
                if (decremented) arithmetic += 2 * cost(I::Addiu);
            }
            if (arithmetic <= branch) {
                expanded.insert(expanded.end(), members.begin(),
                                members.end());
            }
        }
        std::sort(expanded.begin(), expanded.end(),
                  [](const Candidate& left, const Candidate& right) {
                      return left.index < right.index;
                  });
        decided[number] = std::move(expanded);
    }
    bool changed = false;
    for (std::size_t number = 0; number < function.blocks.size();
         ++number) {
        auto& block = function.blocks[number];
        const auto& expanded = decided[number];
        if (expanded.empty()) continue;
        // The condition as a word, -c, and c - 1 of each condition and
        // width, made before the first select that needs them; the
        // widening of a comparison's 0 or 1 folds away later.
        struct Masks {
            machine::Register condition;
            machine::IntegerMode mode;
            std::optional<machine::Register> word;
            std::optional<machine::Register> negated;
            std::optional<machine::Register> decremented;
        };
        std::vector<Masks> masks;
        std::vector<machine::Instruction> rewritten;
        rewritten.reserve(block.instructions.size() + 4 * expanded.size());
        auto next = expanded.begin();
        for (std::size_t index = 0; index < block.instructions.size();
             ++index) {
            if (next == expanded.end() || next->index != index) {
                rewritten.push_back(std::move(block.instructions[index]));
                continue;
            }
            const auto& select = block.instructions[index];
            const auto form = next->form;
            const auto subject = next->subject;
            ++next;
            const auto location = select.location;
            const auto result = select.defs.front();
            const auto mode = result.mode;
            const auto emit = [&](machine::Instruction instruction) {
                instruction.inline_site = select.inline_site;
                instruction.take_debug_place(select);
                rewritten.push_back(std::move(instruction));
            };
            const auto temporary = [&](machine::IntegerMode width) {
                return create_integer_temporary(function, width, location,
                                                "select");
            };
            if (form == Form::Absolute) {
                // s = x >> (bits - 1); |x| = (x ^ s) - s.
                const auto sign = temporary(mode);
                const auto flipped = temporary(mode);
                emit(shift_instruction(Opcode::ShrS, sign, *subject,
                                       mode.bits - 1U, location));
                emit(register_instruction(Opcode::Xor, flipped,
                                          {*subject, sign}, location));
                emit(register_instruction(Opcode::Sub, result,
                                          {flipped, sign}, location));
                changed = true;
                continue;
            }
            const auto condition = select.uses[0];
            auto found = std::find_if(
                masks.begin(), masks.end(), [&](const Masks& entry) {
                    return entry.condition == condition &&
                        entry.mode == mode;
                });
            if (found == masks.end()) {
                masks.push_back({condition, mode, {}, {}, {}});
                found = masks.end() - 1;
            }
            if (!found->word) {
                found->word = temporary(machine::i32);
                emit(register_instruction(Opcode::Zext, *found->word,
                                          {condition}, location));
            }
            const auto truth = select.uses[1];
            const auto falsity = select.uses[2];
            if (form == Form::KeepFalsity) {
                if (!found->decremented) {
                    found->decremented = temporary(mode);
                    auto decrement =
                        target_instruction(Opcode::Add, location);
                    decrement.operands = {
                        register_operand(*found->word),
                        immediate_operand(~std::uint64_t{0}, 0,
                                          machine::i32, true)};
                    decrement.uses = {*found->word};
                    decrement.defs = {*found->decremented};
                    emit(std::move(decrement));
                }
                emit(register_instruction(Opcode::And, result,
                                          {falsity, *found->decremented},
                                          location));
                changed = true;
                continue;
            }
            if (!found->negated) {
                found->negated = temporary(mode);
                emit(register_instruction(Opcode::Neg, *found->negated,
                                          {*found->word}, location));
            }
            if (form == Form::KeepTruth) {
                emit(register_instruction(Opcode::And, result,
                                          {truth, *found->negated},
                                          location));
                changed = true;
                continue;
            }
            const auto difference = temporary(mode);
            const auto chosen = temporary(mode);
            emit(register_instruction(Opcode::Xor, difference,
                                      {truth, falsity}, location));
            emit(register_instruction(Opcode::And, chosen,
                                      {difference, *found->negated},
                                      location));
            emit(register_instruction(Opcode::Xor, result,
                                      {falsity, chosen}, location));
            changed = true;
        }
        block.instructions = std::move(rewritten);
    }
    return changed;
}

// A naked body fuses always: its raw branches name no register.
bool MachineLowerer::fuse_compare_branches(machine::Function& function) {
    if (!options_.compare_branch_fusion && !naked_) return false;
    const bool sunk = sink_branch_comparisons(function);
    std::vector<unsigned> uses(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& instruction : block.instructions) {
            if (instruction.opcode == Opcode::Phi) {
                for (const auto& operand : instruction.operands) {
                    const auto* reg = std::get_if<machine::RegisterOperand>(&operand);
                    if (reg && reg->value.kind == machine::RegisterKind::Virtual &&
                        reg->value.id < uses.size()) ++uses[reg->value.id];
                }
            }
            for (const auto use : instruction.uses) {
                if (use.kind == machine::RegisterKind::Virtual &&
                    use.id < uses.size()) {
                    ++uses[use.id];
                }
            }
        }
    }
    const auto fuse = [&](machine::Block& block) {
        if (block.instructions.empty()) return false;
        const auto terminator_index = block.instructions.size() - 1;
        auto& terminator = block.instructions[terminator_index];
        // A branch on a comparison's falsity, as fused below, branches
        // on the opposite integer comparison.
        const bool negated = !terminator.condition_predicate.empty();
        if (terminator.kind !=
                machine::InstructionKind::ConditionalBranch ||
            (negated && (decode_opcode(terminator.condition_predicate) !=
                             Opcode::Iszero ||
                         terminator.operands.size() != 3)) ||
            terminator.uses.size() != 1 ||
            terminator.operands.size() < 3) {
            return false;
        }
        const auto condition = terminator.uses.front();
        if (condition.kind != machine::RegisterKind::Virtual ||
            condition.id >= uses.size() || uses[condition.id] != 1) {
            return false;
        }
        const auto found = std::find_if(
            block.instructions.begin(),
            block.instructions.begin() +
                static_cast<std::ptrdiff_t>(terminator_index),
            [&](const machine::Instruction& candidate) {
                return candidate.defs.size() == 1 &&
                       candidate.defs.front() == condition;
            });
        if (found == block.instructions.begin() +
                         static_cast<std::ptrdiff_t>(terminator_index) ||
            found->kind != machine::InstructionKind::Target ||
            found->uses.empty() || found->patch || found->may_load ||
            found->may_store) {
            return false;
        }
        auto opcode = decode_opcode(found->opcode);
        // Branch on the OR of the differences. Materializing both
        // tests separately costs two set-less-than instructions.
        if (!naked_ && options_.machine_combine && options_.machine_dce &&
            subtarget_.selected_integer_bits() == 32 &&
            (opcode == Opcode::And || opcode == Opcode::Or) &&
            found->uses.size() == 2 && !found->has_side_effects) {
            const bool equal = opcode == Opcode::And;
            const auto comparison = [&](machine::Register value) -> machine::Instruction* {
                if (value.kind != machine::RegisterKind::Virtual || value.id >= uses.size() ||
                    uses[value.id] != 1) return nullptr;
                const auto at = std::find_if(block.instructions.begin(), found, [&](const auto& insn) {
                    return insn.defs.size() == 1 && insn.defs.front() == value;
                });
                if (at == found || at->kind != machine::InstructionKind::Target || at->patch ||
                    at->has_side_effects || at->may_load || at->may_store || at->uses.empty() ||
                    at->uses.front().mode.bits != 32) return nullptr;
                // A comparison with zero forwards the input itself
                // to the OR, extending its live range.
                if (at->uses.size() == 1 && at->uses.front().kind != machine::RegisterKind::Virtual)
                    return nullptr;
                if (equal && at->opcode == Opcode::Iszero) return &*at;
                if (at->opcode != (equal ? Opcode::CmpEq : Opcode::CmpNe)) return nullptr;
                if (at->uses.size() == 2) return &*at;
                const auto* imm = at->operands.size() == 2
                    ? std::get_if<machine::ImmediateOperand>(&at->operands[1]) : nullptr;
                return imm && !imm->value && !imm->high ? &*at : nullptr;
            };
            auto* left = comparison(found->uses[0]);
            auto* right = comparison(found->uses[1]);
            if (!left || !right) return false;
            const auto difference = [&](machine::Instruction& insn) {
                if (insn.uses.size() == 1) return insn.uses.front();
                const auto word = create_integer_temporary(function, machine::i32, insn.location, "difference");
                insn.opcode = Opcode::Xor;
                insn.defs = {word};
                return word;
            };
            const auto a = difference(*left);
            const auto b = difference(*right);
            const auto either = create_integer_temporary(function, machine::i32, found->location, "difference");
            found->opcode = Opcode::Or;
            found->uses = {a, b};
            found->operands = {register_operand(a), register_operand(b)};
            found->defs = {either};
            terminator.uses = {either};
            terminator.operands[0] = register_operand(either);
            terminator.condition_predicate = equal != negated
                ? machine::TargetOpcodeId{Opcode::Iszero} : machine::TargetOpcodeId{};
            return true;
        }
        if (negated) {
            if (opcode < Opcode::CmpEq || opcode > Opcode::CmpUge) {
                return false;
            }
            opcode = negated_comparison(opcode);
        }
        const bool integer = opcode == Opcode::Iszero ||
            (opcode >= Opcode::CmpEq && opcode <= Opcode::CmpUge);
        const bool floating = opcode == Opcode::Fiszero ||
            (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe);
        // A comparison that may raise a trapped exception has a side
        // effect, but the branch runs it in its own place.
        if (found->has_side_effects && !floating) return false;
        // Other ordered comparisons branch on $at, which a naked body
        // may not write.
        const auto* immediate = found->operands.size() == 2
            ? std::get_if<machine::ImmediateOperand>(&found->operands[1])
            : nullptr;
        const bool needs_at = opcode >= Opcode::CmpSlt &&
            opcode <= Opcode::CmpUge &&
            !(immediate && zero_branches(opcode, immediate->value));
        // A branch tests equality with zero or a register, and order
        // with a register or an immediate that a zero branch or SLTI
        // and SLTIU take.
        const bool testable = !immediate ||
            (opcode == Opcode::CmpEq || opcode == Opcode::CmpNe
                 ? immediate->value == 0 && immediate->high == 0
                 : opcode < Opcode::CmpSlt || opcode > Opcode::CmpUge ||
                       zero_branches(opcode, immediate->value) ||
                       compare_immediate(opcode, immediate->value,
                                         found->uses.front().mode.bits));
        if ((!integer && !floating) || !testable || (naked_ && needs_at) ||
            (!subtarget_.has_feature(Feature::Mips3) &&
             found->uses.front().mode.bits > 32) ||
            (floating && std::next(found) !=
                             block.instructions.begin() +
                                 static_cast<std::ptrdiff_t>(
                                     terminator_index))) {
            return false;
        }
        terminator.condition_predicate = negated
            ? machine::TargetOpcodeId{opcode} : found->opcode;
        terminator.uses = found->uses;
        // An immediate right operand follows the two targets.
        if (found->operands.size() == 2 &&
            std::holds_alternative<machine::ImmediateOperand>(
                found->operands[1])) {
            terminator.operands.push_back(found->operands[1]);
        }
        block.instructions.erase(found);
        return true;
    };
    bool changed = sunk;
    for (auto& block : function.blocks) {
        while (fuse(block)) changed = true;
    }
    if (!subtarget_.has_feature(Feature::Octeon) || !options_.machine_dce)
        return changed;
    std::fill(uses.begin(), uses.end(), 0);
    std::vector<const machine::Instruction*> definitions(uses.size());
    machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
        for (const auto use : instruction.uses) {
            if (use.kind == machine::RegisterKind::Virtual && use.id < uses.size())
                ++uses[use.id];
        }
        if (instruction.defs.size() == 1) {
            const auto result = instruction.defs.front();
            if (result.kind == machine::RegisterKind::Virtual && result.id < definitions.size())
                definitions[result.id] = &instruction;
        }
    });
    for (auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        auto& branch = block.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.uses.size() != 1 || branch.operands.size() < 3 ||
            branch.operands.size() > 4) continue;
        const auto predicate = decode_opcode(branch.condition_predicate);
        if (predicate != Opcode::None && predicate != Opcode::Iszero &&
            predicate != Opcode::CmpEq && predicate != Opcode::CmpNe) continue;
        if (branch.operands.size() == 4) {
            const auto* zero = std::get_if<machine::ImmediateOperand>(&branch.operands.back());
            if (!zero || zero->value != 0 || zero->high != 0) continue;
        }
        const auto test = branch.uses.front();
        if (test.kind != machine::RegisterKind::Virtual || test.id >= uses.size() ||
            uses[test.id] != 1) continue;
        const auto* operation = definitions[test.id];
        if (!operation || operation->kind != machine::InstructionKind::Target ||
            operation->patch || operation->uses.empty()) continue;
        auto source = operation->uses.front();
        std::optional<unsigned> bit;
        if (operation->opcode == Opcode::And && operation->operands.size() == 2) {
            const auto* mask = std::get_if<machine::ImmediateOperand>(&operation->operands[1]);
            if (mask && mask->high == 0 && std::has_single_bit(mask->value))
                bit = static_cast<unsigned>(std::countr_zero(mask->value));
            for (unsigned i = 0; !bit && operation->uses.size() == 2 && i < 2; ++i) {
                const auto candidate = operation->uses[i];
                if (candidate.kind != machine::RegisterKind::Virtual ||
                    candidate.id >= definitions.size()) continue;
                const auto* def = definitions[candidate.id];
                if (!def || def->opcode != Opcode::Constant || def->operands.size() != 1)
                    continue;
                mask = std::get_if<machine::ImmediateOperand>(&def->operands.front());
                if (mask && mask->high == 0 && std::has_single_bit(mask->value)) {
                    bit = static_cast<unsigned>(std::countr_zero(mask->value));
                    source = operation->uses[1 - i];
                }
            }
        } else if (operation->opcode == Opcode::Extract && operation->operands.size() == 3) {
            const auto size = std::get<machine::ImmediateOperand>(operation->operands[2]).value;
            if (size == 1)
                bit = static_cast<unsigned>(std::get<machine::ImmediateOperand>(
                    operation->operands[1]).value);
        }
        if (!bit || *bit >= source.mode.bits) continue;
        const bool zero = predicate == Opcode::Iszero || predicate == Opcode::CmpEq;
        const char* name = *bit >= 32 ? (zero ? "$::_bbit032" : "$::_bbit132")
                                     : (zero ? "$::_bbit0" : "$::_bbit1");
        const auto& target = subtarget_.target();
        const auto forms = find_instruction_forms(target, name);
        if (forms.empty()) continue;
        const auto& form = *forms.front();
        const auto cost = target.form_instructions[instruction_form_id(target, form).value];
        using I = Instruction;
        if (subtarget_.form_conflict(form) ||
            subtarget_.latency(cost) > subtarget_.latency(I::Andi) +
                subtarget_.latency(zero ? I::Beq : I::Bne)) continue;
        branch.opcode = Opcode::BitBranch;
        branch.condition_predicate = Opcode::Machine;
        branch.operands.resize(3);
        branch.operands[0] = immediate_operand(instruction_form_id(target, form).value, 0, machine::i32);
        branch.operands.push_back(register_operand(source));
        branch.operands.push_back(immediate_operand(*bit % 32, 0, machine::i32));
        branch.uses = {source};
        changed = true;
    }
    return changed;
}

// A comparison that only conditional branches read, some in other
// blocks, is formed again before each of them when a branch tests it
// without an instruction of its own: equality with a register or zero,
// or order against zero. As a 0/1 value, an equality costs an XOR and
// an SLTIU besides. (LLVM's CodeGenPrepare sinks a compare into the
// blocks of its users.) The original goes when its block reads it not.
bool MachineLowerer::sink_branch_comparisons(machine::Function& function) {
    const auto count = function.blocks.size();
    // A branch on the value, or on its falsity, which fusion negates.
    const auto branch_reads = [](const machine::Instruction& branch,
                                 const machine::Register& value,
                                 Opcode opcode) {
        if (branch.kind != machine::InstructionKind::ConditionalBranch ||
            branch.uses.size() != 1 || branch.uses.front() != value ||
            branch.operands.size() < 3) {
            return false;
        }
        if (branch.condition_predicate.empty()) return true;
        return decode_opcode(branch.condition_predicate) == Opcode::Iszero &&
            branch.operands.size() == 3 && opcode >= Opcode::CmpEq &&
            opcode <= Opcode::CmpUge;
    };
    std::vector<std::vector<std::pair<std::uint32_t, bool>>> readers(
        function.virtual_registers.size());
    std::vector<bool> other_reads(function.virtual_registers.size());
    std::vector<bool> complement(function.virtual_registers.size());
    std::vector<std::optional<std::pair<std::uint32_t, std::size_t>>>
        definitions(function.virtual_registers.size());
    for (std::uint32_t block = 0; block < count; ++block) {
        const auto& instructions = function.blocks[block].instructions;
        for (std::size_t index = 0; index < instructions.size(); ++index) {
            const auto& value = instructions[index];
            const bool terminator = index + 1 == instructions.size();
            for (const auto& use : value.uses) {
                if (use.kind != machine::RegisterKind::Virtual ||
                    use.id >= readers.size()) {
                    continue;
                }
                if (terminator && value.kind ==
                        machine::InstructionKind::ConditionalBranch &&
                    value.uses.size() == 1) {
                    readers[use.id].emplace_back(block, false);
                } else {
                    other_reads[use.id] = true;
                }
            }
            if (value.kind != machine::InstructionKind::Target ||
                value.defs.size() != 1 || value.uses.empty() ||
                value.patch || value.may_load || value.may_store ||
                value.has_side_effects ||
                value.defs.front().kind != machine::RegisterKind::Virtual ||
                value.defs.front().id >= definitions.size()) {
                continue;
            }
            const auto opcode = decode_opcode(value.opcode);
            const auto* immediate = value.operands.size() == 2
                ? std::get_if<machine::ImmediateOperand>(&value.operands[1])
                : nullptr;
            const bool zero = immediate && immediate->value == 0 &&
                immediate->high == 0;
            const bool free = opcode == Opcode::Iszero ||
                ((opcode == Opcode::CmpEq || opcode == Opcode::CmpNe) &&
                 (!immediate || zero)) ||
                (opcode >= Opcode::CmpSlt && opcode <= Opcode::CmpUge &&
                 zero && zero_branches(opcode));
            // A shared SLT need not materialize its complement if
            // all readers can test the opposite sense instead.
            bool invert = false;
            if (!free && opcode >= Opcode::CmpSlt && opcode <= Opcode::CmpUge) {
                if (immediate) {
                    const auto form = compare_immediate(opcode, immediate->value, value.uses.front().mode.bits);
                    invert = form && form->complement;
                } else {
                    invert = opcode == Opcode::CmpSle || opcode == Opcode::CmpUle ||
                        opcode == Opcode::CmpSge || opcode == Opcode::CmpUge;
                }
            }
            if ((!free && !invert) || (!subtarget_.has_feature(Feature::Mips3) &&
                          value.uses.front().mode.bits > 32) ||
                !std::all_of(value.uses.begin(), value.uses.end(),
                             [](const machine::Register& use) {
                                 return use.kind ==
                                     machine::RegisterKind::Virtual;
                             })) {
                continue;
            }
            definitions[value.defs.front().id] = std::pair{block, index};
            complement[value.defs.front().id] = invert;
        }
    }
    bool changed = false;
    for (std::uint32_t id = 0; id < definitions.size(); ++id) {
        if (!definitions[id] || other_reads[id] || readers[id].size() < 2) {
            continue;
        }
        const auto [home, index] = *definitions[id];
        const auto original = function.blocks[home].instructions[index];
        const auto opcode = decode_opcode(original.opcode);
        const auto value = original.defs.front();
        if (!std::all_of(readers[id].begin(), readers[id].end(),
                         [&](const auto& reader) {
                             return branch_reads(
                                 function.blocks[reader.first].instructions.back(),
                                 value, opcode);
                         })) {
            continue;
        }
        if (complement[id]) {
            // At a split on an independent condition, the shared SLT
            // can fill the split's slot. A branch in the defining
            // block that reads the result needs it before the slot.
            if (function.blocks[home].instructions.back().kind !=
                    machine::InstructionKind::ConditionalBranch ||
                std::ranges::any_of(readers[id], [home](const auto& reader) {
                    return reader.first == home;
                })) continue;
            function.blocks[home].instructions[index].opcode = negated_comparison(opcode);
            for (const auto& [block, ignored] : readers[id]) {
                auto& predicate = function.blocks[block].instructions.back().condition_predicate;
                predicate = predicate.empty() ? machine::TargetOpcodeId{Opcode::Iszero}
                                              : machine::TargetOpcodeId{};
            }
            changed = true;
            continue;
        }
        bool kept = false;
        for (const auto& [block, ignored] : readers[id]) {
            (void)ignored;
            if (block == home) {
                kept = true;
                continue;
            }
            auto copy = original;
            copy.defs.front() = create_integer_temporary(
                function, value.mode, original.location, "condition");
            auto& instructions = function.blocks[block].instructions;
            instructions.back().uses.front() = copy.defs.front();
            instructions.insert(std::prev(instructions.end()), std::move(copy));
        }
        if (!kept) {
            auto& instructions = function.blocks[home].instructions;
            instructions.erase(instructions.begin() +
                               static_cast<std::ptrdiff_t>(index));
            // Later definitions of this block moved down one.
            for (auto& definition : definitions) {
                if (definition && definition->first == home &&
                    definition->second > index) {
                    --definition->second;
                }
            }
        }
        changed = true;
    }
    return changed;
}

} // namespace detail

} // namespace cross::mips
