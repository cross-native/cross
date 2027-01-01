// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/copies.hpp"
#include "backend/native/debug_info.hpp"
#include "middle/mir_analysis.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace cross::x86_64 {

// A copy into a fixed register, which loads straight into it.
bool fixed_register_copy(const machine::Instruction& instruction) {
    return instruction.kind == machine::InstructionKind::Copy &&
           instruction.defs.size() == 1 &&
           instruction.defs.front().kind == machine::RegisterKind::Physical;
}

// Whether two registers name the same storage after allocation.
bool same_storage(const machine::Function& function, machine::Register left,
                  machine::Register right) {
    const auto storage = [&](machine::Register value)
        -> std::optional<std::uint32_t> {
        if (value.kind == machine::RegisterKind::Physical) return value.id;
        if (value.kind != machine::RegisterKind::Virtual ||
            value.id >= function.virtual_register_assignments.size() ||
            !function.virtual_register_assignments[value.id]) {
            return std::nullopt;
        }
        return function.virtual_register_assignments[value.id]->value;
    };
    return left == right || (storage(left) && storage(left) == storage(right));
}

// A contraction reads the product's operands at the add. Any intervening
// write to an aliased register or reused spill home prevents the fold.
bool operands_intact(const CopyLocations& locations, const machine::Instruction& first,
                     const machine::Instruction& second) {
    const auto storage = [&](machine::Register reg) {
        auto key = locations(reg);
        if (key.kind == CopyLocation::Kind::Fixed) key.kind = CopyLocation::Kind::Physical;
        return key;
    };
    for (const auto* between = &first + 1; between != &second; ++between) {
        if (between->kind == machine::InstructionKind::Call) return false;
        for (const auto operand : first.uses) {
            const auto held = storage(operand);
            const auto writes = [&](machine::Register reg) { return storage(reg) == held; };
            if (std::any_of(between->defs.begin(), between->defs.end(), writes) ||
                std::any_of(between->clobbers.begin(), between->clobbers.end(), writes)) return false;
        }
    }
    return true;
}

// The selected instruction may be one of several words of a frame access.
void preserve_slot_access(const machine::Instruction& original, machine::Instruction& word) {
    if (original.operands.empty() || (!word.may_load && !word.may_store)) return;
    const auto* frame = std::get_if<machine::StackSlotOperand>(&original.operands.front());
    if (!frame || (original.may_load != word.may_load) || (original.may_store != word.may_store))
        return;
    for (const auto& operand : word.operands) {
        const auto* field = std::get_if<machine::StackSlotOperand>(&operand);
        if (!field || field->slot != frame->slot) continue;
        word.has_side_effects = original.has_side_effects;
        word.may_trap = original.may_trap;
        if (original.memory) {
            word.memory = original.memory;
            const auto delta = static_cast<std::uint32_t>(field->offset - frame->offset);
            word.memory->address.offset += delta;
            word.memory->size = (field->mode.bits + 7U) / 8U;
            if (word.memory->record_offset) *word.memory->record_offset += delta;
        }
        return;
    }
}

void append_location_move(std::vector<machine::Instruction>& code,
                            const machine::Instruction& branch,
                            Opcode opcode, machine::Operand source, machine::Operand target) {
    if (source == target) return;
    machine::Instruction move;
    move.opcode = opcode;
    move.location = branch.location;
    move.inline_site = branch.inline_site;
    move.take_debug_place(branch);
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&source))
        move.uses.push_back(reg->value);
    else move.may_load = std::holds_alternative<machine::StackSlotOperand>(source);
    if (const auto* reg = std::get_if<machine::RegisterOperand>(&target))
        move.defs.push_back(reg->value);
    else move.may_store = true;
    if (opcode == Opcode::X87SlotStore) move.clobbers = move.uses;
    if (opcode == Opcode::PhiExchange) {
        move.uses.push_back(move.defs.front());
        move.defs.push_back(move.uses.front());
    }
    move.operands = {std::move(source), std::move(target)};
    preserve_slot_access(branch, move);
    code.push_back(std::move(move));
}

} // namespace cross::x86_64
