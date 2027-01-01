// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "target/mips/native_backend.hpp"
#include "target/mips/operands.hpp"
#include "middle/shrink_wrap.hpp"
#include "target/mips/features.hpp"
#include "target/mips/function_plan.hpp"
#include "target/mips/machine_description.hpp"

#include <cstddef>
#include <optional>

namespace cross::mips {

namespace detail {

// Whether a load or store adds an immediate displacement to its base in one
// instruction, which an absolute address formed for it may replace by the
// address's low part (doublewords on MIPS I and II, and doubleword FPR
// accesses on MIPS I, take two).
bool displacement_access(const machine::Instruction& value, const Subtarget& subtarget) {
    const auto opcode = decode_opcode(value.opcode);
    const bool store = opcode == Opcode::PointerStore || opcode == Opcode::FpointerStore;
    const bool floating = opcode == Opcode::FpointerLoad || opcode == Opcode::FpointerStore;
    if ((!store && !floating && opcode != Opcode::PointerLoadSigned &&
         opcode != Opcode::PointerLoadUnsigned) ||
        value.uses.size() != (store ? 2U : 1U) || value.defs.size() != (store ? 0U : 1U) ||
        (value.operands.size() >= 2 &&
         std::holds_alternative<machine::SymbolOperand>(value.operands.back()))) {
        return false;
    }
    const auto bits = store ? value.uses[1].mode.bits : value.defs.front().mode.bits;
    return bits <= 32 || subtarget.has_feature(floating ? Feature::Mips2 : Feature::Mips3);
}

// Whether the reads of a value without a color form it again, which then has
// no home and whose definition emits nothing.
bool formed_value(const machine::Function& function, machine::Register value) {
    return value.kind == machine::RegisterKind::Virtual &&
           value.id < function.virtual_register_assignments.size() &&
           !function.virtual_register_assignments[value.id] &&
           machine::rematerialized(function, value.id);
}

// Whether two values without a color share a home register.
bool same_home_register(const machine::Function& function, machine::Register left,
                        machine::Register right) {
    if (left.kind != machine::RegisterKind::Virtual ||
        right.kind != machine::RegisterKind::Virtual) {
        return false;
    }
    const auto home = machine::home_register(function, left.id);
    return home && home == machine::home_register(function, right.id);
}

// The symbol of the %lo that a load or store adds to an address register.
const machine::SymbolOperand* low_part_symbol(const machine::Instruction& value) {
    switch (decode_opcode(value.opcode)) {
    case Opcode::PointerLoadSigned:
    case Opcode::PointerLoadUnsigned:
    case Opcode::FpointerLoad:
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
        return value.operands.size() >= 2
            ? std::get_if<machine::SymbolOperand>(&value.operands.back()) : nullptr;
    case Opcode::IndexedLoadSigned:
    case Opcode::IndexedLoadUnsigned:
    case Opcode::FindexedLoad:
        return value.operands.size() == 4
            ? std::get_if<machine::SymbolOperand>(&value.operands[2]) : nullptr;
    default:
        return nullptr;
    }
}

// Keep the access and its effects, replacing only its address and opcode.
bool select_frame_access(machine::Instruction& value, machine::StackSlotOperand slot) {
    switch (decode_opcode(value.opcode)) {
    case Opcode::PointerLoadSigned:
    case Opcode::IndexedLoadSigned: value.opcode = Opcode::LoadSigned; break;
    case Opcode::PointerLoadUnsigned:
    case Opcode::IndexedLoadUnsigned: value.opcode = Opcode::LoadUnsigned; break;
    case Opcode::FpointerLoad:
    case Opcode::FindexedLoad: value.opcode = Opcode::Fload; break;
    case Opcode::PointerStore: value.opcode = Opcode::Store; break;
    case Opcode::FpointerStore: value.opcode = Opcode::Fstore; break;
    default: return false;
    }
    value.operands = {slot};
    if (value.may_store) {
        const auto data = value.uses.back();
        value.uses = {data};
        value.operands.push_back(machine::RegisterOperand{data});
    } else {
        value.uses.clear();
    }
    return true;
}

// The index of a store's stored value among its uses.
std::optional<std::size_t> stored_value(const machine::Instruction& value) {
    if (value.kind != machine::InstructionKind::Target) {
        return std::nullopt;
    }
    switch (decode_opcode(value.opcode)) {
    case Opcode::Store:
    case Opcode::Fstore:
    case Opcode::GlobalStore:
    case Opcode::FglobalStore:
        return value.uses.size() == 1 ? std::optional<std::size_t>{0}
                                      : std::nullopt;
    case Opcode::PointerStore:
    case Opcode::FpointerStore:
        return value.uses.size() == 2 ? std::optional<std::size_t>{1}
                                      : std::nullopt;
    default: return std::nullopt;
    }
}

std::optional<Opcode> other_bank(Opcode opcode) {
    switch (opcode) {
    case Opcode::Store: return Opcode::Fstore;
    case Opcode::Fstore: return Opcode::Store;
    case Opcode::GlobalStore: return Opcode::FglobalStore;
    case Opcode::FglobalStore: return Opcode::GlobalStore;
    case Opcode::PointerStore: return Opcode::FpointerStore;
    case Opcode::FpointerStore: return Opcode::PointerStore;
    case Opcode::LoadSigned:
    case Opcode::LoadUnsigned: return Opcode::Fload;
    case Opcode::Fload: return Opcode::LoadSigned;
    case Opcode::PointerLoadSigned:
    case Opcode::PointerLoadUnsigned: return Opcode::FpointerLoad;
    case Opcode::FpointerLoad: return Opcode::PointerLoadSigned;
    case Opcode::IndexedLoadSigned:
    case Opcode::IndexedLoadUnsigned: return Opcode::FindexedLoad;
    case Opcode::FindexedLoad: return Opcode::IndexedLoadSigned;
    case Opcode::GlobalLoadSigned:
    case Opcode::GlobalLoadUnsigned: return Opcode::FglobalLoad;
    case Opcode::FglobalLoad: return Opcode::GlobalLoadSigned;
    default: return std::nullopt;
    }
}

// Accesses to register homes use the bank that owns the bits. Narrow
// integer loads and stores need their original extension or truncation.
std::optional<machine::Register> register_home_access(const machine::Function& function,
                                                       const machine::Instruction& value) {
    if (value.kind != machine::InstructionKind::Target || value.patch ||
        !other_bank(decode_opcode(value.opcode))) return std::nullopt;
    machine::Register data;
    if (const auto index = stored_value(value)) {
        data = value.uses[*index];
    } else if (value.defs.size() == 1 && value.may_load) {
        data = value.defs.front();
    } else return std::nullopt;
    if (data.kind != machine::RegisterKind::Virtual ||
        !machine::home_register(function, data.id)) return std::nullopt;
    const auto* slot = std::get_if<machine::StackSlotOperand>(&value.operands.front());
    const auto bits = slot ? slot->mode.bits : data.mode.bits;
    if ((bits != 32 && bits != 64) || bits != (data.mode.bits > 32 ? 64 : 32))
        return std::nullopt;
    return data;
}

bool bank_transfer(Opcode opcode) {
    return opcode >= Opcode::Mtc1 && opcode <= Opcode::Dmfc1;
}

// A floating operation whose only side effect is that it may raise a
// trapped exception. It may move while it keeps its order with loads and
// with every other operation that may trap.
bool trap_only(const machine::Instruction& value) {
    if (value.kind != machine::InstructionKind::Target ||
        !value.has_side_effects || value.patch || value.may_load ||
        value.may_store) {
        return false;
    }
    const auto opcode = decode_opcode(value.opcode);
    switch (opcode) {
    case Opcode::Fadd:
    case Opcode::Fsub:
    case Opcode::Fmul:
    case Opcode::Fdiv:
    case Opcode::Fiszero:
    case Opcode::Sitofp:
    case Opcode::Uitofp:
    case Opcode::Fptosi:
    case Opcode::Fptoui:
    case Opcode::FtruncateInt:
    case Opcode::Fextend:
    case Opcode::Ftruncate: return true;
    default: return opcode >= Opcode::FcmpEq && opcode <= Opcode::FcmpGe;
    }
}

} // namespace detail

} // namespace cross::mips
