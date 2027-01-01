// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/mips/native_backend.hpp"
#include "target/mips/function_plan.hpp"

#include <cstdint>
#include <optional>
#include <unordered_set>

namespace cross::mips {

namespace detail {

// Control moves address one flag register and VSAR selects one
// accumulator slice. Keep the same effects on both sides of allocation.
inline std::optional<unsigned> rsp_resource(const InstructionEntry& form,
                                            const machine::Instruction& word, std::string_view name) {
    const auto it = std::ranges::find(rsp_resources, name);
    if (it == rsp_resources.end()) return {};
    const auto index = static_cast<unsigned>(it - rsp_resources.begin());
    const auto op = form.assembly_mnemonic;
    if (op == "cfc2" || op == "ctc2" || op == "vsar") {
        const auto number = std::get<machine::ImmediateOperand>(word.operands.back()).value;
        if (op == "vsar" ? number != 8 + index : number + 3 != index) return {};
    }
    return index;
}

machine::Operand register_operand(machine::Register value);

machine::Operand immediate_operand(std::uint64_t low, std::uint64_t high,
                                   machine::IntegerMode mode,
                                   bool is_signed = false);

machine::Operand stack_operand(machine::StackSlotId slot,
                               machine::IntegerMode mode);

machine::Operand block_operand(machine::BlockId block);

machine::TargetOpcodeId integer_binary_opcode(
    mir::BinaryOperation operation);

std::optional<std::uint32_t> home_store_value(
    const machine::Function& function, const machine::Instruction& instruction);

std::unordered_set<std::uint32_t> stored_homes(const machine::Function& function);

Opcode swapped_comparison(Opcode predicate);

std::optional<Opcode> zero_branches(Opcode predicate, std::uint64_t field = 0);

bool select_integer_branches(machine::Function& function, bool duplicated = false);

} // namespace detail

} // namespace cross::mips
