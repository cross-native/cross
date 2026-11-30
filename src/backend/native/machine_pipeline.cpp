// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pipeline.hpp"

#include "backend/native/machine_print.hpp"
#include "backend/native/standalone_audit.hpp"
#include "middle/machine_ir.hpp"
#include "target/backend.hpp"

namespace cross::native {

namespace {

mir::ManagedAssembly select_and_emit(
    const TargetBackend& backend, mir::ManagedModule& managed_module,
    hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug,
    Diagnostics& diagnostics) {
    auto module = backend.lower_machine(
        managed_module, hir_module, subtarget, options, diagnostics);
    if (diagnostics.errors() != 0 || !machine::verify(module, diagnostics)) {
        return {};
    }
    if (!backend.finalize_machine(module, hir_module, subtarget, options, diagnostics) ||
        !machine::verify(module, diagnostics)) return {};
    if (!backend.verify_machine(module, subtarget, options, diagnostics) ||
        !audit_standalone(module, hir_module, backend, subtarget, diagnostics)) {
        return {};
    }
    if (!backend.prints_final_machine_layout()) {
        const MachinePrinter printer(options, backend.machine_names(), hir_module,
                                     diagnostics);
        for (const auto& function : module.functions) {
            printer.print(MachinePoint::Final, function);
        }
    }
    return backend.emit_machine_assembly_with_debug(
        module, managed_module, hir_module, subtarget, options, debug,
        diagnostics);
}

} // namespace

mir::ManagedAssembly run_machine_pipeline(
    const TargetBackend& backend, mir::ManagedModule& managed_module,
    hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug, Diagnostics& diagnostics) {
    DiagnosticBuffer buffer;
    Diagnostics selection(diagnostics, buffer);
    auto assembly = select_and_emit(backend, managed_module, hir_module, subtarget,
                                    options, debug, selection);
    buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
    return assembly;
}

} // namespace cross::native
