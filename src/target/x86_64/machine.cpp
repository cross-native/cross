// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/machine.hpp"
#include "backend/native/debug_info.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string_view>

namespace cross::x86_64 {

bool selects_digit_division(const Subtarget& subtarget, const CompilerOptions& options) {
    return options.wide_digit_division &&
           options.optimize_for != OptimizationGoal::Size &&
           options.optimize_for != OptimizationGoal::MinimumSize &&
           subtarget.has_instruction(Instruction::Divq) &&
           subtarget.latency(Instruction::Divq) < 64U * subtarget.latency(Instruction::Shlq);
}

// BMI2 shifts take their count in any register where the -march CPU has
// them; the legacy forms take it in CL.
bool selects_bmi2_shifts(const Subtarget& subtarget) {
    if (!subtarget.has_feature(Feature::Bmi2)) return false;
    for (const auto shift : {Instruction::Shlxl, Instruction::Shlxq,
                             Instruction::Sarxl, Instruction::Sarxq,
                             Instruction::Shrxl, Instruction::Shrxq}) {
        if (!subtarget.has_instruction(shift)) return false;
    }
    return true;
}

std::string_view flags_condition(machine::TargetOpcodeId opcode) {
    switch (decode_opcode(opcode)) {
    case Opcode::FlagsBackedgeEq:
    case Opcode::FlagsEq: return "e";
    case Opcode::FlagsNe: return "ne";
    case Opcode::FlagsSlt: return "l";
    case Opcode::FlagsSle: return "le";
    case Opcode::FlagsSgt: return "g";
    case Opcode::FlagsSge: return "ge";
    case Opcode::FlagsBackedgeUlt:
    case Opcode::FlagsUlt: return "b";
    case Opcode::FlagsUle: return "be";
    case Opcode::FlagsUgt: return "a";
    case Opcode::FlagsUge: return "ae";
    case Opcode::FlagsSign: return "s";
    case Opcode::FlagsNotSign: return "ns";
    case Opcode::FlagsParity: return "p";
    case Opcode::FlagsNotParity: return "np";
    default: return {};
    }
}

Opcode inverse_flags(machine::TargetOpcodeId predicate) {
    switch (decode_opcode(predicate)) {
    case Opcode::FlagsEq: case Opcode::FlagsBackedgeEq: return Opcode::FlagsNe;
    case Opcode::FlagsNe: return Opcode::FlagsEq;
    case Opcode::FlagsSlt: return Opcode::FlagsSge;
    case Opcode::FlagsSle: return Opcode::FlagsSgt;
    case Opcode::FlagsSgt: return Opcode::FlagsSle;
    case Opcode::FlagsSge: return Opcode::FlagsSlt;
    case Opcode::FlagsUlt: case Opcode::FlagsBackedgeUlt: return Opcode::FlagsUge;
    case Opcode::FlagsUle: return Opcode::FlagsUgt;
    case Opcode::FlagsUgt: return Opcode::FlagsUle;
    case Opcode::FlagsUge: return Opcode::FlagsUlt;
    case Opcode::FlagsSign: return Opcode::FlagsNotSign;
    case Opcode::FlagsNotSign: return Opcode::FlagsSign;
    case Opcode::FlagsParity: return Opcode::FlagsNotParity;
    case Opcode::FlagsNotParity: return Opcode::FlagsParity;
    case Opcode::FlagsFloatEq: return Opcode::FlagsFloatNe;
    case Opcode::FlagsFloatNe: return Opcode::FlagsFloatEq;
    default: return Opcode::Invalid;
    }
}

bool defines_arithmetic_flags(const machine::Instruction& value) {
    return std::any_of(value.clobbers.begin(), value.clobbers.end(),
        [](machine::Register reg) {
            return reg.kind == machine::RegisterKind::Physical &&
                   reg.id == flags_storage.value;
        });
}

bool same_fused_select_condition(const machine::Instruction& left,
                                 const machine::Instruction& right) {
    // A borrow select's subtraction is also its result.
    if (left.opcode != Opcode::Select || right.opcode != Opcode::Select ||
        left.condition_predicate.empty() ||
        left.condition_predicate == Opcode::SubBorrowImm ||
        left.condition_predicate != right.condition_predicate ||
        left.uses.size() < 3 || right.uses.size() < 3 ||
        left.operands.size() < 2 || right.operands.size() < 2) {
        return false;
    }
    const auto left_use_end = left.uses.end() - 2;
    const auto right_use_end = right.uses.end() - 2;
    const auto left_operand_end = left.operands.end() - 2;
    const auto right_operand_end = right.operands.end() - 2;
    return std::distance(left.uses.begin(), left_use_end) ==
               std::distance(right.uses.begin(), right_use_end) &&
           std::equal(left.uses.begin(), left_use_end, right.uses.begin()) &&
           std::distance(left.operands.begin(), left_operand_end) ==
               std::distance(right.operands.begin(), right_operand_end) &&
           std::equal(
               left.operands.begin(), left_operand_end, right.operands.begin());
}

bool division_or_high_product(machine::TargetOpcodeId opcode) {
    return opcode == Opcode::Sdiv || opcode == Opcode::Udiv ||
           opcode == Opcode::Srem || opcode == Opcode::Urem ||
           opcode == Opcode::Sdivrem || opcode == Opcode::Udivrem ||
           opcode == Opcode::Mulhs || opcode == Opcode::Mulhu ||
           opcode == Opcode::WideningMultiply || opcode == Opcode::WideningMultiplySigned;
}

std::string_view scalar_arithmetic(machine::TargetOpcodeId opcode) {
    if (opcode == Opcode::Add) return "add";
    if (opcode == Opcode::Sub) return "sub";
    if (opcode == Opcode::Mul) return "imul";
    if (opcode == Opcode::And) return "and";
    if (opcode == Opcode::Or) return "or";
    if (opcode == Opcode::Xor) return "xor";
    return {};
}

std::string_view scalar_float_arithmetic(machine::TargetOpcodeId opcode) {
    if (opcode == Opcode::Fadd) return "add";
    if (opcode == Opcode::Fsub) return "sub";
    if (opcode == Opcode::Fmul) return "mul";
    if (opcode == Opcode::Fdiv) return "div";
    if (opcode == Opcode::FselectMin) return "min";
    if (opcode == Opcode::FselectMax) return "max";
    return {};
}

bool fixed_arithmetic(machine::TargetOpcodeId opcode) {
    return opcode == Opcode::Divide || opcode == Opcode::DivideSigned ||
           opcode == Opcode::Product || opcode == Opcode::ProductSigned ||
           opcode == Opcode::DividendSign || opcode == Opcode::DividendZero;
}

std::string_view variable_shift(machine::TargetOpcodeId opcode) {
    if (opcode == Opcode::Shl) return "shl";
    if (opcode == Opcode::ShrS) return "sar";
    if (opcode == Opcode::ShrU) return "shr";
    if (opcode == Opcode::Rotl) return "rol";
    if (opcode == Opcode::Rotr) return "ror";
    return {};
}

std::string_view three_operand_shift(machine::TargetOpcodeId opcode) {
    if (opcode == Opcode::Shlx) return "shlx";
    if (opcode == Opcode::Sarx) return "sarx";
    if (opcode == Opcode::Shrx) return "shrx";
    return {};
}

machine::Register fixed_gpr(std::string_view name, machine::IntegerMode mode) {
    return machine::Register::physical_register(
        {find_register_view(name)->storage_id}, mode);
}

machine::Operand register_operand(machine::Register value) {
    return machine::RegisterOperand{value};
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

bool phi_instruction(const machine::Instruction& instruction) {
    return instruction.opcode == Opcode::Phi ||
           instruction.opcode == Opcode::Fphi ||
           instruction.opcode == Opcode::Vphi;
}

std::optional<std::size_t> register_unit(const machine::Function& function,
                                         machine::Register reg) {
    if (reg.kind == machine::RegisterKind::Physical) return reg.id;
    if (const auto color = machine::storage_register(function, reg.id)) return color->value;
    return std::nullopt;
}

} // namespace cross::x86_64
