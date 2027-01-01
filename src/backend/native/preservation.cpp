// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "backend/native/preservation.hpp"

#include "backend/native/interfaces.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::native {

CallPreservation preserved_by_calls(const RegisterFile& file, const Subtarget& subtarget,
                                    const CompilerOptions& options, const AbiEntry& abi,
                                    const TargetFacts& facts) {
    return call_preservation(file, subtarget.target(), abi, options.position_independent,
        [&](std::string_view name) -> std::optional<machine::PhysicalRegisterId> {
            if (const auto unit = facts.unit(name)) return machine::PhysicalRegisterId{*unit};
            return std::nullopt;
        });
}

CallPreservation preserved_by_function(const RegisterFile& file, const Subtarget& subtarget,
                                       const CompilerOptions& options, const hir::Module& module,
                                       const hir::Function& entity, const TargetFacts& facts) {
    const auto& target = subtarget.target();
    auto own = preserved_by_calls(file, subtarget, options, *interfaces::abi_model(entity.abi, target), facts);
    if (hir::fully_custom(module, entity) && !entity.naked) {
        for (std::uint32_t unit = 0; unit < file.units.size(); ++unit)
            if (facts.transports(unit)) own.preserved_bits[unit] = file.units[unit].bits;
    }
    // The link and machine status registers have dedicated interrupt
    // transfers. Ordinary allocator homes cover the data registers.
    const auto& abi = *interfaces::abi_model(entity.abi, target);
    if (abi.interrupt_return != InterruptReturn::Ordinary) {
        for (unsigned unit = 0; unit < file.units.size(); ++unit)
            if (!facts.transports(unit) || unit == facts.link_register)
                own.preserved_bits[unit] = 0;
    }
    // Frame lowering restores the stack pointer; it has no ordinary
    // callee-save home.
    own.preserved_bits[facts.stack_pointer] = 0;
    for (const auto& name : entity.clobbers) {
        if (const auto unit = facts.unit(name)) own.preserved_bits[*unit] = 0;
    }
    const auto output = [&](const auto& endpoint) {
        if (const auto name = interfaces::output_register(target, endpoint))
            if (const auto unit = facts.unit(*name)) own.preserved_bits[*unit] = 0;
    };
    output(entity.result_location);
    for (const auto& parameter : entity.parameters)
        if (parameter.mode != ParameterMode::In) output(parameter.physical_location);
    return own;
}

bool naked_writable(const hir::Function& entity, std::span<const std::uint32_t> results, std::uint32_t unit,
                    const TargetFacts& facts) {
    const auto matches = [&](std::string_view name) { return facts.unit(name) == unit; };
    return unit == facts.stack_pointer || std::ranges::any_of(entity.clobbers, matches) ||
           std::ranges::find(results, unit) != results.end() ||
           std::ranges::any_of(entity.parameters, [&](const hir::Parameter& parameter) {
               return parameter.mode != ParameterMode::In && parameter.physical_location &&
                      matches(*parameter.physical_location);
           });
}

void constrain_naked_registers(RegisterFile& file, const hir::Function& entity,
                               std::span<const std::uint32_t> results, const TargetFacts& facts) {
    if (!entity.naked) return;
    for (std::uint32_t unit = 0; unit < file.units.size(); ++unit)
        if (unit == facts.stack_pointer || !naked_writable(entity, results, unit, facts))
            file.reserved.insert(unit);
}

} // namespace cross::native
