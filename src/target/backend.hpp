// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir.hpp"
#include "middle/raw_mir.hpp"
#include "target/dispatch.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cross {

struct CompilerOptions;
class Diagnostics;
class Subtarget;
struct TargetInfo;

namespace native {
class DebugInfo;
struct MachineNames;
}

// Production code-generation boundary implemented once per architecture.
// The driver and middle end never name architecture ABI-plan or instruction
// selector types; a RISC backend can use the same HIR/MIR while supplying its
// own legalization, Machine IR, scheduling, allocation, and printer pipeline.
class TargetBackend {
public:
    virtual ~TargetBackend() = default;

    [[nodiscard]] virtual std::string_view architecture() const = 0;

    // The spellings of this target's opcodes and registers in printed
    // Machine IR.
    [[nodiscard]] virtual native::MachineNames machine_names() const = 0;

    // Validate architecture-specific HIR contracts early enough that later
    // source/body diagnostics can still be accumulated in the same run.
    [[nodiscard]] virtual bool validate_hir(
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, Diagnostics& diagnostics) const = 0;

    // Resolve initializer-table entries once their addresses are typed.
    virtual void resolve_table_entries(data::Module&, hir::Module&,
                                       const Subtarget&) const {}

    [[nodiscard]] virtual mir::RawModule lower_raw(
        const hir::Module& hir_module, const Subtarget& subtarget,
        Diagnostics& diagnostics) const = 0;

    // Prices shared by MIR switch conversion and machine table formation.
    [[nodiscard]] virtual native::JumpTableCosts dispatch_costs(
        const Subtarget&, const CompilerOptions&, unsigned address_bits) const = 0;

    // The target's classified boundary channels for MIR pressure queries.
    [[nodiscard]] virtual mir::InterfaceRegisters interface_registers() const {
        return nullptr;
    }

    // The instructions that a call of `callee` spends passing its arguments
    // and result through the interface the target gives the callee, counted
    // as transport_instructions counts them; none when the target does not
    // classify that interface.
    [[nodiscard]] virtual std::optional<unsigned> call_transport(
        const hir::Module&, const Subtarget&, const CompilerOptions&,
        const hir::Function&) const {
        return std::nullopt;
    }

    // hir::AbiEndpoints for a target that places naked endpoints.
    [[nodiscard]] virtual std::vector<std::optional<std::string>> abi_endpoint_registers(
        const hir::Module&, const Subtarget&, const hir::Function& function) const {
        return std::vector<std::optional<std::string>>(function.parameters.size() + 1);
    }

    [[nodiscard]] virtual mir::AssemblyBundle emit_raw_assembly(
        const mir::RawModule& raw_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, Diagnostics& diagnostics) const = 0;

    // Runs target legality and ABI planning before any output mode diverges.
    // It may specialize surviving calls, but must leave verified managed MIR
    // as the authoritative representation consumed by native and debug paths.
    [[nodiscard]] virtual bool prepare_managed(
        mir::ManagedModule& managed_module, hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        Diagnostics& diagnostics) const = 0;

    // This nonvirtual entry point runs the common native machine pipeline:
    // target selection, structural and target verification, standalone
    // auditing, then target assembly emission.
    [[nodiscard]] mir::ManagedAssembly emit_managed_assembly(
        mir::ManagedModule& managed_module, hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        native::DebugInfo& debug, Diagnostics& diagnostics) const;

    // An alternate instruction set for out-of-line numerical operations
    // with the same calling convention as their callers.
    [[nodiscard]] virtual std::optional<Subtarget> operation_subtarget(
        const Subtarget&, const CompilerOptions&, Diagnostics&) const;

    virtual std::optional<mir::ManagedAssembly> incremental_assembly(
        mir::ManagedModule&, hir::Module&, const Subtarget&, const CompilerOptions&,
        native::DebugInfo&, Diagnostics&) const { return std::nullopt; }

    [[nodiscard]] virtual machine::Module lower_machine(
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options,
        Diagnostics& diagnostics) const = 0;

    [[nodiscard]] virtual bool finalize_machine(
        machine::Module&, const hir::Module&, const Subtarget&,
        const CompilerOptions&, Diagnostics&) const {
        return true;
    }

    [[nodiscard]] virtual bool verify_machine(
        const machine::Module&, const Subtarget&, const CompilerOptions&,
        Diagnostics&) const {
        return true;
    }

    // References provided by the object format or platform ABI, such as a
    // linker-created table, may have no declaration in the source.
    [[nodiscard]] virtual bool is_implicit_machine_symbol(
        const machine::SymbolOperand&, const Subtarget&) const {
        return false;
    }

    // Final spelling of assembler directives shared with data and debug output.
    virtual void format_directives(std::string&, const Subtarget&) const {}

    // Targets that plan layout with their assembly lowering print the final
    // dump after that plan has been selected.
    [[nodiscard]] virtual bool prints_final_machine_layout() const { return false; }

    [[nodiscard]] virtual mir::ManagedAssembly emit_machine_assembly(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        Diagnostics& diagnostics) const = 0;

    // Emitters that describe their functions in `debug` (line rows,
    // call-frame directives, and address ranges) override these; the
    // defaults emit the same code and describe nothing.
    [[nodiscard]] virtual mir::AssemblyBundle emit_raw_assembly_with_debug(
        const mir::RawModule& raw_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, native::DebugInfo&,
        Diagnostics& diagnostics) const {
        return emit_raw_assembly(raw_module, managed_module, hir_module,
                                 subtarget, options, diagnostics);
    }
    [[nodiscard]] virtual mir::ManagedAssembly emit_machine_assembly_with_debug(
        machine::Module& machine_module,
        const mir::ManagedModule& managed_module,
        const hir::Module& hir_module,
        const Subtarget& subtarget, const CompilerOptions& options,
        native::DebugInfo&, Diagnostics& diagnostics) const {
        return emit_machine_assembly(machine_module, managed_module,
                                     hir_module, subtarget, options,
                                     diagnostics);
    }
};

[[nodiscard]] const std::vector<const TargetBackend*>& all_target_backends();
[[nodiscard]] const TargetBackend* target_backend_for(
    const TargetInfo& target);

} // namespace cross
