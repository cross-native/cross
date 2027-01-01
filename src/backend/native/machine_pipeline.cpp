// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "backend/native/machine_pipeline.hpp"
#include "backend/native/data_emitter.hpp"
#include "middle/codegen_module.hpp"

#include "backend/native/machine_print.hpp"
#include "backend/native/standalone_audit.hpp"
#include "middle/machine_ir.hpp"
#include "target/backend.hpp"
#include "target/subtarget.hpp"

#include <algorithm>

namespace cross::native {

std::string embedded_assembly(const codegen::ModuleView& module, const Subtarget& cpu,
                              const CompilerOptions& options, Diagnostics& diagnostics) {
    mir::ManagedModule selected;
    for (const auto& body : module.managed().functions) {
        if (!module.hir().function(body.source).naked) continue;
        selected.definitions.insert(body.source.value);
        selected.functions.push_back(body);
    }
    std::string text;
    if (!selected.functions.empty()) {
        const auto& backend = *target_backend_for(cpu.target());
        auto machine = backend.lower_machine(selected, module.hir(), cpu, options, diagnostics);
        if (!prepare_machine_assembly(machine, backend, module.hir(), cpu, options, diagnostics)) return {};
        auto output = backend.emit_machine_assembly(machine, selected, module.hir(), cpu, options, diagnostics);
        text = std::move(output.header);
        for (const auto& function : output.functions) text += function.text;
    }
    text += emit_patch_data_assembly(module, cpu, options, diagnostics);
    return text;
}

bool prepare_machine_assembly(machine::Module& module, const TargetBackend& backend,
                              const hir::Module& hir_module, const Subtarget& subtarget,
                              const CompilerOptions& options, Diagnostics& diagnostics) {
    for (auto& f : module.functions) f.target_override = hir_module.function(f.source).target_override;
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
    return managed.functions.size() > 1 && !options.debug_info && !options.section_group &&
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
    auto assembly = finish_machine_pipeline(std::move(module), backend, managed_module, hir_module,
                                            subtarget, options, debug, selection);
    buffer.replay(diagnostics, DiagnosticBuffer::Errors::OncePerLocation);
    return assembly;
}

} // namespace cross::native
