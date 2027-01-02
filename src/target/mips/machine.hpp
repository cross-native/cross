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

// The low accumulator among the units of rsp_resource.
constexpr unsigned rsp_low = 1U << 2;
// The carry and the "not equal" flags (VCO).
constexpr unsigned rsp_carry = 1U << 3;

// A vector of zeros from VXOR or of ones from VNXOR, which write the low
// accumulator, or from memory where a sum needs that.
inline bool zero_vector(const machine::Instruction& word) {
    return decode_opcode(word.opcode) == Opcode::RspSplat && !word.may_load &&
        word.uses.front().kind == machine::RegisterKind::Physical && !word.uses.front().id;
}

// The clocks inside a sum: a zero vector is loaded, while each lane of a
// copy passes through one scalar register, whose load it waits for.
inline unsigned lane_transfers(const machine::Instruction& word) {
    return zero_vector(word) ? 1 : 32;
}

// Whether an operation that writes the carry and the "not equal" flags of
// the RSP (VCO) always leaves them clear.
inline bool clears_carry(const InstructionEntry& form) {
    const auto op = form.assembly_mnemonic;
    return std::ranges::find(form.implicit_writes, "vco") != form.implicit_writes.end() &&
        op != "vaddc" && op != "vsubc" && op != "vch" && op != "ctc2";
}

inline bool clears_carry(const InstructionEntry& form, const machine::Instruction& word) {
    if (form.assembly_mnemonic != "ctc2") return clears_carry(form);
    return word.uses.size() == 1 && word.uses.front().kind == machine::RegisterKind::Physical && !word.uses.front().id &&
        !std::get<machine::ImmediateOperand>(word.operands.back()).value;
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
