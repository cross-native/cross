// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/machine.hpp"
#include "middle/shrink_wrap.hpp"
#include "model/model.hpp"
#include "target/mips/bit_operations.hpp"
#include "target/mips/conversions.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/instructions.hpp"
#include "target/mips/machine_description.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace cross::mips {

namespace detail {

// Whether a function's floating operations that may raise a trapped
// exception keep their order with each other and with memory accesses: its
// exception behavior is `strict` and the environment traps something.
bool trap_order(const CompilerOptions& options, const hir::Function& entity) {
    return options.floating_environment.traps != 0 &&
           entity.exception_behavior.value_or(
               options.floating_environment.behavior) ==
               floating::ExceptionBehavior::Strict;
}

bool phi_instruction(const machine::Instruction& instruction) {
    return instruction.opcode == Opcode::Phi;
}

bool floating_predicate(Opcode opcode) {
    return opcode == Opcode::Fiszero ||
        (opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe);
}

unsigned condition_latency(const Subtarget& subtarget,
                           const machine::Instruction& compare) {
    using I = Instruction;
    const bool single = compare.uses.front().mode.bits <= 32;
    const bool r6 = release6(subtarget);
    auto opcode = r6 ? (single ? I::CmpEqS : I::CmpEqD)
                     : (single ? I::CEqS : I::CEqD);
    switch (decode_opcode(compare.condition_predicate)) {
    case Opcode::FcmpLt:
    case Opcode::FcmpGt:
        opcode = r6 ? (single ? I::CmpSltS : I::CmpSltD)
                    : (single ? I::CLtS : I::CLtD);
        break;
    case Opcode::FcmpLe:
    case Opcode::FcmpGe:
        opcode = r6 ? (single ? I::CmpSleS : I::CmpSleD)
                    : (single ? I::CLeS : I::CLeD);
        break;
    default: break;
    }
    const auto minimum = r6 || subtarget.has_feature(Feature::FpuCompareInterlocks) ? 1U : 2U;
    return std::max(minimum, subtarget.latency(opcode));
}

// Split after allocation so this keeps the branch's existing input
// assignments and Release 6's reserved condition register.
machine::Instruction select_float_condition(const Subtarget& subtarget,
                                            const machine::Instruction& branch) {
    machine::Instruction compare;
    compare.opcode = Opcode::FloatCondition;
    compare.condition_predicate = branch.kind == machine::InstructionKind::ConditionalBranch
        ? branch.condition_predicate : branch.opcode;
    compare.location = branch.location;
    compare.inline_site = branch.inline_site;
    compare.may_trap = branch.may_trap;
    compare.has_side_effects = branch.has_side_effects;
    compare.uses = branch.uses;
    const auto condition = release6(subtarget)
        ? release6_condition_register(subtarget) : fcc0;
    compare.defs.push_back(machine::Register::physical_register(
        condition, release6(subtarget) ? compare.uses.front().mode : machine::i1));
    for (const auto use : compare.uses) compare.operands.emplace_back(machine::RegisterOperand{use});
    return compare;
}

machine::Instruction read_float_condition(machine::Instruction branch,
                                          const machine::Instruction& compare) {
    branch.condition_predicate = decode_opcode(compare.condition_predicate) == Opcode::FcmpNe
        ? Opcode::BranchFloatFalse : Opcode::BranchFloatTrue;
    branch.uses = compare.defs;
    branch.operands.resize(3);
    branch.operands.front() = machine::RegisterOperand{branch.uses.front()};
    return branch;
}

machine::Operand register_operand(machine::Register value) {
    return machine::RegisterOperand{value};
}

// The scheduler-visible start of a split HI/LO operation, and the moves
// from HI or LO that read its results.
bool split_hilo_start(Opcode opcode) {
    return opcode == Opcode::MulStart || opcode == Opcode::MultuStart ||
        opcode == Opcode::DivStart || opcode == Opcode::DivuStart;
}

bool split_hilo_read(Opcode opcode) {
    return opcode == Opcode::MoveFromLo || opcode == Opcode::MoveFromHi;
}

machine::Operand immediate_operand(std::uint64_t low, std::uint64_t high,
                                   machine::IntegerMode mode,
                                   bool is_signed) {
    return machine::ImmediateOperand{low, high, mode, is_signed};
}

machine::Operand stack_operand(machine::StackSlotId slot,
                               machine::IntegerMode mode) {
    return machine::StackSlotOperand{slot, 0, mode};
}

machine::Operand block_operand(machine::BlockId block) {
    return machine::BlockOperand{block};
}

machine::TargetOpcodeId integer_binary_opcode(
    mir::BinaryOperation operation) {
    using mir::BinaryOperation;
    switch (operation) {
    case BinaryOperation::Add: return Opcode::Add;
    case BinaryOperation::Subtract: return Opcode::Sub;
    case BinaryOperation::Multiply: return Opcode::Mul;
    case BinaryOperation::SignedDivide: return Opcode::Sdiv;
    case BinaryOperation::UnsignedDivide: return Opcode::Udiv;
    case BinaryOperation::SignedRemainder: return Opcode::Srem;
    case BinaryOperation::UnsignedRemainder: return Opcode::Urem;
    case BinaryOperation::BitAnd: return Opcode::And;
    case BinaryOperation::BitOr: return Opcode::Or;
    case BinaryOperation::BitXor: return Opcode::Xor;
    case BinaryOperation::ShiftLeft: return Opcode::Shl;
    case BinaryOperation::ShiftRightArithmetic: return Opcode::ShrS;
    case BinaryOperation::ShiftRightLogical: return Opcode::ShrU;
    case BinaryOperation::RotateLeft: return Opcode::Rotl;
    case BinaryOperation::RotateRight: return Opcode::Rotr;
    case BinaryOperation::UnsignedMultiplyHigh: return Opcode::Mulhu;
    case BinaryOperation::SignedMultiplyHigh: return Opcode::Mulhs;
    case BinaryOperation::Equal: return Opcode::CmpEq;
    case BinaryOperation::NotEqual: return Opcode::CmpNe;
    case BinaryOperation::SignedLess: return Opcode::CmpSlt;
    case BinaryOperation::SignedLessEqual: return Opcode::CmpSle;
    case BinaryOperation::SignedGreater: return Opcode::CmpSgt;
    case BinaryOperation::SignedGreaterEqual: return Opcode::CmpSge;
    case BinaryOperation::UnsignedLess: return Opcode::CmpUlt;
    case BinaryOperation::UnsignedLessEqual: return Opcode::CmpUle;
    case BinaryOperation::UnsignedGreater: return Opcode::CmpUgt;
    case BinaryOperation::UnsignedGreaterEqual: return Opcode::CmpUge;
    }
    return Opcode::Invalid;
}

// The value that `instruction` stores to the value's own home, which its
// definition does for a value that calls split (store_split_definitions).
std::optional<std::uint32_t> home_store_value(
    const machine::Function& function, const machine::Instruction& instruction) {
    const auto opcode = decode_opcode(instruction.opcode);
    if ((opcode != Opcode::Store && opcode != Opcode::Fstore) ||
        instruction.uses.size() != 1 || instruction.operands.empty() ||
        instruction.uses.front().kind != machine::RegisterKind::Virtual) {
        return std::nullopt;
    }
    const auto* slot = std::get_if<machine::StackSlotOperand>(&instruction.operands.front());
    const auto value = instruction.uses.front().id;
    if (!slot || function.stack_slots[slot->slot.value].spill_for !=
                     machine::VirtualRegisterId{value}) {
        return std::nullopt;
    }
    return value;
}

// The values whose homes their definitions store, so that the calls that
// split them only reload them.
std::unordered_set<std::uint32_t> stored_homes(const machine::Function& function) {
    std::unordered_set<std::uint32_t> result;
    machine::for_each_instruction(function, [&](const machine::Instruction& instruction) {
        if (const auto value = home_store_value(function, instruction)) result.insert(*value);
    });
    return result;
}

std::optional<CompareImmediate> compare_immediate(Opcode predicate,
                                                  std::uint64_t constant,
                                                  unsigned bits) {
    if (predicate < Opcode::CmpSlt || predicate > Opcode::CmpUge ||
        bits == 0 || bits > 64) {
        return std::nullopt;
    }
    const auto mask =
        bits == 64 ? ~std::uint64_t{} : (std::uint64_t{1} << bits) - 1U;
    const bool is_unsigned = predicate >= Opcode::CmpUlt;
    const bool inclusive = predicate == Opcode::CmpSle ||
        predicate == Opcode::CmpSgt || predicate == Opcode::CmpUle ||
        predicate == Opcode::CmpUgt;
    auto value = constant & mask;
    if (inclusive) {
        // x <= c is x < c + 1 unless c is the largest value.
        if (value == (is_unsigned ? mask : mask >> 1U)) return std::nullopt;
        value = (value + 1U) & mask;
    }
    if (bits < 64 && ((value >> (bits - 1U)) & 1U) != 0) value |= ~mask;
    const auto field = static_cast<std::int64_t>(value);
    if (field < std::numeric_limits<std::int16_t>::min() ||
        field > std::numeric_limits<std::int16_t>::max()) {
        return std::nullopt;
    }
    return CompareImmediate{
        is_unsigned, field,
        predicate == Opcode::CmpSge || predicate == Opcode::CmpSgt ||
            predicate == Opcode::CmpUge || predicate == Opcode::CmpUgt};
}

std::string_view integer_word_mnemonic(Opcode opcode) {
    switch (opcode) {
    case Opcode::Lui: return "lui";
    case Opcode::Ori:
    case Opcode::OriLow: return "ori";
    case Opcode::Addiu: return "addiu";
    case Opcode::Daddiu: return "daddiu";
    case Opcode::Dsll: return "dsll";
    case Opcode::Dsll32: return "dsll32";
    case Opcode::Dsrl: return "dsrl";
    case Opcode::Dsrl32: return "dsrl32";
    case Opcode::Sll: return "sll";
    case Opcode::Sra: return "sra";
    case Opcode::XorWord: return "xor";
    case Opcode::Xori: return "xori";
    case Opcode::Slt: return "slt";
    case Opcode::Sltu: return "sltu";
    case Opcode::Slti: return "slti";
    case Opcode::Sltiu: return "sltiu";
    default: return {};
    }
}

// The predicate with its operands exchanged.
Opcode swapped_comparison(Opcode predicate) {
    switch (predicate) {
    case Opcode::CmpSlt: return Opcode::CmpSgt;
    case Opcode::CmpSle: return Opcode::CmpSge;
    case Opcode::CmpSgt: return Opcode::CmpSlt;
    case Opcode::CmpSge: return Opcode::CmpSle;
    case Opcode::CmpUlt: return Opcode::CmpUgt;
    case Opcode::CmpUle: return Opcode::CmpUge;
    case Opcode::CmpUgt: return Opcode::CmpUlt;
    case Opcode::CmpUge: return Opcode::CmpUle;
    default: return predicate;
    }
}

std::optional<Opcode> zero_branches(Opcode predicate, std::uint64_t field) {
    if (field == 1) {
        switch (predicate) {
        case Opcode::CmpSlt: return Opcode::Blez;
        case Opcode::CmpSge: return Opcode::Bgtz;
        case Opcode::CmpUlt: return Opcode::Beqz;
        case Opcode::CmpUge: return Opcode::Bnez;
        default: return std::nullopt;
        }
    }
    if (field == static_cast<std::uint64_t>(-1)) {
        if (predicate == Opcode::CmpSgt) return Opcode::Bgez;
        if (predicate == Opcode::CmpSle) return Opcode::Bltz;
    }
    if (field != 0) return std::nullopt;
    switch (predicate) {
    case Opcode::CmpSlt: return Opcode::Bltz;
    case Opcode::CmpSge: return Opcode::Bgez;
    case Opcode::CmpSle: return Opcode::Blez;
    case Opcode::CmpSgt: return Opcode::Bgtz;
    case Opcode::CmpUgt: return Opcode::Bnez;
    case Opcode::CmpUle: return Opcode::Beqz;
    default: return std::nullopt;
    }
}

Opcode invert_branch(Opcode opcode) {
    switch (opcode) {
    case Opcode::Beq: return Opcode::Bne;
    case Opcode::Bne: return Opcode::Beq;
    case Opcode::Bltz: return Opcode::Bgez;
    case Opcode::Bgez: return Opcode::Bltz;
    case Opcode::Blez: return Opcode::Bgtz;
    case Opcode::Bgtz: return Opcode::Blez;
    case Opcode::Bnez: return Opcode::Beqz;
    case Opcode::Beqz: return Opcode::Bnez;
    case Opcode::BranchFloatTrue: return Opcode::BranchFloatFalse;
    case Opcode::BranchFloatFalse: return Opcode::BranchFloatTrue;
    default: std::abort();
    }
}

// Keep allocation's choice of inputs. A fused order test uses the same
// comparison words as a value, folding its final complement into the branch.
bool select_integer_branches(machine::Function& function, bool duplicated) {
    bool changed = false;
    for (auto& block : function.blocks) {
        if (block.instructions.empty()) continue;
        auto& branch = block.instructions.back();
        if (branch.kind != machine::InstructionKind::ConditionalBranch) continue;
        const auto predicate = decode_opcode(branch.condition_predicate);
        if (predicate == Opcode::Machine || floating_predicate(predicate) || (predicate >= Opcode::Beq && predicate <= Opcode::Bnez)) continue;
        const auto left = branch.uses.front();
        const auto zero = machine::Register::physical_register({0}, left.mode);
        const auto* immediate = branch.operands.size() == 4
            ? std::get_if<machine::ImmediateOperand>(&branch.operands.back()) : nullptr;
        auto direct = immediate ? zero_branches(predicate, immediate->value)
                                : std::nullopt;
        if (duplicated && !immediate && branch.uses.size() == 2 &&
            block.instructions.size() > 2 && block.sampled_executions().value_or(0)) {
            // A copied test of a loaded bound can use a direct zero
            // branch. Its initializer stays available for the load gap
            // and for the successor PHIs.
            const auto& value = block.instructions[block.instructions.size() - 2];
            const auto* constant = value.opcode == Opcode::Constant && !value.operands.empty()
                ? std::get_if<machine::ImmediateOperand>(&value.operands.front()) : nullptr;
            if (constant && constant->value == 0 && constant->high == 0 && value.defs.size() == 1) {
                const auto right = branch.uses.back();
                const auto loaded = [&](machine::Register input) {
                    return std::any_of(block.instructions.begin(), block.instructions.end() - 2,
                        [&](const auto& op) {
                            return op.may_load && op.defs.size() == 1 && op.defs.front() == input;
                        });
                };
                if (value.defs.front() == left && loaded(right)) {
                    direct = zero_branches(swapped_comparison(predicate));
                    if (direct) branch.uses = {right};
                } else if (value.defs.front() == right && loaded(left)) {
                    direct = zero_branches(predicate);
                    if (direct) branch.uses = {left};
                }
            }
        }
        Opcode form = Opcode::Bne;
        std::optional<machine::Instruction> compare;
        if (direct) {
            form = *direct;
        } else if (predicate >= Opcode::CmpSlt && predicate <= Opcode::CmpUge) {
            const auto result = machine::Register::physical_register({1}, machine::i32);
            comparison_parts(predicate, immediate, result, left,
                immediate ? zero : branch.uses.at(1),
                [&](Opcode word, machine::Register dst, std::initializer_list<machine::Register> uses,
                    std::optional<std::int64_t> field) {
                    if (word == Opcode::Xori) {
                        form = Opcode::Beq;
                        return;
                    }
                    auto& op = compare.emplace();
                    op.opcode = word;
                    op.location = branch.location;
                    op.inline_site = branch.inline_site;
                    op.take_debug_place(branch);
                    op.defs = {dst};
                    op.uses = uses;
                    if (field) op.operands.emplace_back(machine::ImmediateOperand{
                        static_cast<std::uint64_t>(*field), 0, left.mode, true});
                });
            branch.uses = {result, machine::Register::physical_register({0}, result.mode)};
        } else {
            if (predicate == Opcode::Iszero || predicate == Opcode::CmpEq) form = Opcode::Beq;
            if (branch.uses.size() == 1) branch.uses.push_back(zero);
        }
        branch.condition_predicate = form;
        branch.operands.resize(3);
        branch.operands.front() = machine::RegisterOperand{branch.uses.front()};
        if (branch.uses.size() == 2)
            branch.operands.emplace_back(machine::RegisterOperand{branch.uses.back()});
        if (compare) block.instructions.insert(block.instructions.end() - 1, std::move(*compare));
        changed = true;
    }
    return changed;
}

const ModelInstruction& registry_entry(const TargetInfo& target, const InstructionEntry& form) {
    const auto& table = *model_registry().instruction_table(target.architecture);
    const auto& entry = table.entry(table.builtin_entries[instruction_form_id(target, form).value]);
    return entry.is_alias() ? table.entry(entry.alias_entry) : entry;
}

} // namespace detail

} // namespace cross::mips
