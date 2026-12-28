// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pipeline.hpp"

#include "backend/native/machine_print.hpp"
#include "backend/native/standalone_audit.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir_share.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::native {

bool prepare_machine_assembly(machine::Module& module, const TargetBackend& backend,
                              const hir::Module& hir_module, const Subtarget& subtarget,
                              const CompilerOptions& options, Diagnostics& diagnostics) {
    // Backends with a final lowering step also verify its input.
    if (diagnostics.errors() != 0 ||
        !backend.finalize_machine(module, hir_module, subtarget, options, diagnostics) ||
        !machine::verify(module, diagnostics)) return false;
    if (!backend.verify_machine(module, subtarget, options, diagnostics) ||
        !audit_standalone(module, hir_module, backend, subtarget, diagnostics)) {
        return false;
    }
    if (!backend.prints_final_machine_layout()) {
        const MachinePrinter printer(options, backend.machine_names(), hir_module,
                                     diagnostics);
        for (const auto& function : module.functions) {
            printer.print(MachinePoint::Final, function);
        }
    }
    return true;
}

bool prints_functions_alone(const mir::ManagedModule& managed, const Subtarget& subtarget,
                            const CompilerOptions& options) {
    return managed.functions.size() > 1 && !options.debug_info && !options.group_sections &&
        options.print_machine_after.empty() && managed.probe_functions.empty() && !subtarget.lacks_instructions() &&
        std::ranges::none_of(managed.functions, [](const auto& body) {
            return std::ranges::any_of(body.values, [](const auto& value) {
                return value.rare.get() && value.rare->patch_sink;
            });
        });
}

mir::ManagedAssembly finish_machine_pipeline(
    machine::Module module,
    const TargetBackend& backend, const mir::ManagedModule& managed_module,
    const hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug, Diagnostics& diagnostics) {
    if (!prepare_machine_assembly(module, backend, hir_module, subtarget, options, diagnostics)) return {};
    return backend.emit_machine_assembly_with_debug(
        module, managed_module, hir_module, subtarget, options, debug,
        diagnostics);
}


mir::ManagedAssembly run_machine_pipeline(
    const TargetBackend& backend, mir::ManagedModule& managed_module,
    hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug, Diagnostics& diagnostics) {
    DiagnosticBuffer buffer;
    Diagnostics selection(diagnostics, buffer);
    if (auto result = backend.incremental_assembly(managed_module, hir_module, subtarget,
                                                   options, debug, selection)) {
        buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
        return std::move(*result);
    }
    auto module = backend.lower_machine(managed_module, hir_module, subtarget, options, selection);
    // The module path (including debug builds) must finalize and check
    // each function in the same instruction set as individual selection.
    const auto routine = [&](const auto& f) { return mir::shared_operation(hir_module.function(f.source)); };
    const auto alternate = std::ranges::any_of(module.functions, routine)
        ? backend.operation_subtarget(subtarget, options, selection) : std::nullopt;
    machine::Module operations;
    if (alternate) {
        for (auto& f : module.functions)
            if (routine(f)) operations.functions.push_back(std::move(f));
        std::erase_if(module.functions, routine);
    }
    auto assembly = finish_machine_pipeline(std::move(module), backend, managed_module, hir_module,
                                            subtarget, options, debug, selection);
    if (alternate) {
        auto extra = finish_machine_pipeline(std::move(operations), backend, managed_module, hir_module,
                                             *alternate, options, debug, selection);
        for (auto& f : extra.functions) assembly.functions.push_back(std::move(f));
    }
    buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
    return assembly;
}

} // namespace cross::native
