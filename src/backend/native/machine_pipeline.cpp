// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pipeline.hpp"

#include "backend/native/machine_print.hpp"
#include "backend/native/standalone_audit.hpp"
#include "middle/machine_ir.hpp"
#include "target/backend.hpp"

namespace cross::native {

bool prepare_machine_assembly(machine::Module& module, const TargetBackend& backend,
                              const hir::Module& hir_module, const Subtarget& subtarget,
                              const CompilerOptions& options, Diagnostics& diagnostics) {
    if (diagnostics.errors() != 0 || !machine::verify(module, diagnostics)) {
        return false;
    }
    if (!backend.finalize_machine(module, hir_module, subtarget, options, diagnostics) ||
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
    if (options.whole_program && options.function_sections &&
        (options.fit_function_cache || !resolved_text(options, "f.incremental-cache").empty())) {
        if (auto result = backend.incremental_assembly(managed_module, hir_module, subtarget,
                                                       options, debug, selection)) {
            buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
            return std::move(*result);
        }
    }
    auto module = backend.lower_machine(managed_module, hir_module, subtarget, options, selection);
    auto assembly = finish_machine_pipeline(std::move(module), backend, managed_module, hir_module,
                                            subtarget, options, debug, selection);
    buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
    return assembly;
}

} // namespace cross::native
