// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace cross::x86_64 {

bool selects_digit_division(const Subtarget& subtarget, const CompilerOptions& options);

bool selects_bmi2_shifts(const Subtarget& subtarget);

std::string_view flags_condition(machine::TargetOpcodeId opcode);

Opcode inverse_flags(machine::TargetOpcodeId predicate);

bool defines_arithmetic_flags(const machine::Instruction& value);

// Dependent integer load on an L1 hit. The mnemonic costs alone
// do not account for the memory operand.
constexpr unsigned cache_hit_latency = 4;

bool same_fused_select_condition(const machine::Instruction& left,
                                 const machine::Instruction& right);

bool division_or_high_product(machine::TargetOpcodeId opcode);

std::string_view scalar_arithmetic(machine::TargetOpcodeId opcode);

std::string_view scalar_float_arithmetic(machine::TargetOpcodeId opcode);

bool fixed_arithmetic(machine::TargetOpcodeId opcode);

std::string_view variable_shift(machine::TargetOpcodeId opcode);

std::string_view three_operand_shift(machine::TargetOpcodeId opcode);

machine::Register fixed_gpr(std::string_view name, machine::IntegerMode mode);

machine::Operand register_operand(machine::Register value);

machine::Operand immediate_operand(std::uint64_t low, std::uint64_t high,
                                   machine::IntegerMode mode,
                                   bool is_signed = false);

machine::Operand stack_operand(machine::StackSlotId slot,
                               machine::IntegerMode mode);

bool phi_instruction(const machine::Instruction& instruction);

inline std::optional<std::size_t> register_unit(const machine::Function& function,
                                                machine::Register reg) {
    if (reg.kind == machine::RegisterKind::Physical) return reg.id;
    if (const auto color = machine::storage_register(function, reg.id)) return color->value;
    return std::nullopt;
}

} // namespace cross::x86_64
