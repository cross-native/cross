// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/register_file.hpp"

#include "target/abi_lowering.hpp"

#include <algorithm>

namespace cross::native {

bool CallPreservation::preserves(RegisterCandidate candidate, unsigned bits) const {
    const auto unit_bits = (bits + candidate.count - 1U) / candidate.count;
    for (unsigned unit = candidate.first; unit < candidate.first + unsigned(candidate.count); ++unit) {
        if (preserved_bits[unit] < unit_bits) return false;
    }
    return true;
}
DenseSet CallPreservation::required_saves(const CallPreservation& callee) const {
    DenseSet result(preserved_bits.size());
    for (std::size_t unit = 0; unit < preserved_bits.size(); ++unit) {
        if (preserved_bits[unit] > callee.preserved_bits[unit]) result.insert(unit);
    }
    return result;
}
std::optional<std::uint16_t> RegisterFile::class_for(
    machine::VirtualRegisterClass kind, unsigned bits) const {
    for (const auto& rule : class_rules) {
        if (rule.kind == kind && bits >= rule.minimum_bits && bits <= rule.maximum_bits) {
            return rule.register_class;
        }
    }
    return std::nullopt;
}
DenseSet RegisterFile::candidate_units(RegisterCandidate candidate) const {
    DenseSet result(units.size());
    insert_units(result, candidate);
    return result;
}
bool RegisterFile::available(RegisterCandidate candidate) const {
    if (candidate.first + unsigned(candidate.count) > units.size()) return false;
    bool result = true;
    each_unit(candidate, [&](unsigned unit) {
        result &= units[unit].bits && !reserved.contains(unit);
    });
    return result;
}

RegisterFile build_register_file(const TargetInfo& target, const CompilerOptions& options,
    const AbiEntry& abi, const RegisterIdentity& identity,
    std::span<const machine::PhysicalRegisterId> released) {
    RegisterFile result;
    for (const auto& view : target.registers) {
        const auto id = identity(view.name);
        if (!id) continue;
        if (id->value >= result.units.size()) result.units.resize(id->value + 1);
        auto& unit = result.units[id->value];
        unit.id = *id;
        unit.bits = std::max(unit.bits, static_cast<std::uint16_t>(view.bits));
        unit.register_class = view.register_class;
        unit.compiler_owned |= view.compiler_owned;
        unit.writable &= view.instruction_writable;
    }
    result.reserved = DenseSet(result.units.size());
    for (const auto& view : target.registers) {
        if (auto id = identity(view.name); id &&
            ((view.compiler_owned && std::find(released.begin(), released.end(), *id) == released.end()) ||
             !view.instruction_writable ||
             register_reserved(target, options, abi, view.name))) {
            result.reserved.insert(id->value);
        }
    }
    return result;
}
CallPreservation call_preservation(const RegisterFile& file, const TargetInfo& target,
    const AbiEntry& abi, bool pic, const RegisterIdentity& identity) {
    CallPreservation result;
    if (abi.no_caller) {
        result.preserved_bits.resize(file.units.size());
        return result;
    }
    for (const auto& unit : file.units) {
        const auto bits = unit.register_class == "integer" && unit.writable
            ? preserved_integer_bits(abi, unit.bits) : unit.bits;
        result.preserved_bits.push_back(static_cast<std::uint16_t>(bits));
    }
    // Some wide views have no names for their individual parts (ARM
    // D16-D31). Clobber all their allocation units.
    const auto clobber = [&](std::string_view name) {
        const auto id = identity(name);
        if (!id || !file.units[id->value].writable) return;
        const auto* view = file.part_bits ? find_register(target, name) : nullptr;
        const auto span = file.view(id->value, view ? view->bits : file.units[id->value].bits);
        file.each_unit(span, [&](unsigned unit) { result.preserved_bits[unit] = 0; });
    };
    for (const auto& name : abi.call_clobbers) clobber(name);
    if (pic) for (const auto& name : abi.pic_call_clobbers) clobber(name);
    for (const auto& name : abi.call_preserved_views) {
        if (auto id = identity(name)) {
            result.preserved_bits[id->value] = static_cast<std::uint16_t>(find_register(target, name)->bits);
        }
    }
    for (const auto& bank : abi.banks)
        for (const auto& name : bank.results) clobber(name);
    return result;
}
CallPreservation instruction_preservation(const RegisterFile& file,
    const machine::Instruction& call) {
    CallPreservation result;
    for (const auto& unit : file.units) result.preserved_bits.push_back(unit.bits);
    for (const auto* regs : {&call.clobbers, &call.defs}) for (const auto reg : *regs) {
        if (reg.kind != machine::RegisterKind::Physical || !file.units[reg.id].writable) continue;
        // A wide result covers several units, as an ARM D register does.
        file.each_unit(file.view(reg.id, reg.mode.bits), [&](unsigned unit) { result.preserved_bits[unit] = 0; });
    }
    for (auto reg : call.call_preserved_views) result.preserved_bits[reg.id] = reg.mode.bits;
    return result;
}

} // namespace cross::native
