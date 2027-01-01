// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/expansion_audit.hpp"
#include "backend/native/debug_info.hpp"
#include "backend/native/machine_liveness.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine.hpp"
#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <vector>

namespace cross::x86_64 {

bool reads_unit(const machine::Function& function, const machine::Instruction& inst,
                std::size_t unit) {
    return std::ranges::any_of(inst.uses, [&](auto reg) {
        return register_unit(function, reg) == unit;
    });
}

bool edge_reads_unit(const machine::Function& function, const native::MachineLiveness& live,
                     machine::BlockId from, const machine::Block& target, std::size_t unit,
                     const machine::Instruction* replaced_phi) {
    if (live.blocks[live.index(target.id)].in.contains(unit)) return true;
    for (const auto& phi : target.instructions) {
        if (!phi_instruction(phi) || &phi == replaced_phi) continue;
        for (std::size_t i = 0; i + 1 < phi.operands.size(); i += 2) {
            if (std::get<machine::BlockOperand>(phi.operands[i]).target == from &&
                register_unit(function,
                    std::get<machine::RegisterOperand>(phi.operands[i + 1]).value) == unit)
                return true;
        }
    }
    return false;
}

// A selected memory operand can replace a virtual use with its spill slot.
std::vector<unsigned> allocated_value_reads(const machine::Function& function) {
    std::vector<unsigned> reads(function.virtual_registers.size());
    for (const auto& block : function.blocks) {
        for (const auto& inst : block.instructions) {
            for (const auto reg : inst.uses)
                if (reg.kind == machine::RegisterKind::Virtual) ++reads[reg.id];
            if (!inst.may_load) continue;
            for (const auto& operand : inst.operands) {
                const auto* slot = std::get_if<machine::StackSlotOperand>(&operand);
                if (!slot) continue;
                const auto value = function.stack_slots[slot->slot.value].spill_for;
                if (value && !std::ranges::any_of(inst.uses, [&](auto reg) {
                        return reg.kind == machine::RegisterKind::Virtual && reg.id == value->value;
                    })) ++reads[value->value];
            }
        }
    }
    return reads;
}

bool writes_dword_value(const machine::Instruction& value) {
    if (value.defs.size() != 1 || value.defs.front().mode.bits != 32) return false;
    const auto op = value.opcode;
    const auto base = base_opcode(op);
    // Same-width casts or a zero-count shift can leave the register unchanged.
    const bool widening = (op == Opcode::Zext || op == Opcode::Sext) &&
        !value.uses.empty() && value.uses.front().mode.bits < 32;
    const auto* count = value.operands.size() >= 2
        ? std::get_if<machine::ImmediateOperand>(&value.operands[1]) : nullptr;
    const bool shifted = (op == Opcode::ShlImm || op == Opcode::ShrUImm ||
                          op == Opcode::ShrSImm || op == Opcode::RotlImm ||
                          op == Opcode::RotrImm) &&
        count && count->value % 32U != 0;
    return base == Opcode::Add || base == Opcode::Sub || base == Opcode::And ||
        base == Opcode::Or || base == Opcode::Xor || op == Opcode::Mul ||
        shifted || op == Opcode::Shlx || op == Opcode::Sarx || op == Opcode::Shrx ||
        op == Opcode::Neg || op == Opcode::Not || op == Opcode::Bswap ||
        op == Opcode::ScalarCmov || op == Opcode::ScalarCmovInverted ||
        op == Opcode::PointerLoad || op == Opcode::ScalarPointerLoad ||
        op == Opcode::IndexedLoad || op == Opcode::ScalarIndexedLoad ||
        op == Opcode::Load || op == Opcode::ZextLoad || op == Opcode::SextLoad ||
        widening;
}

} // namespace cross::x86_64
