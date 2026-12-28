// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The part of a backend that depends on the ABI models and the shared
// allocator instead of the instruction set: interfaces of private functions,
// the order of lowering, what callers learn of their callees, and the
// function caches.

#include "backend/native/function_cache.hpp"
#include "backend/native/function_selector.hpp"
#include "backend/native/machine_pass.hpp"
#include "backend/native/machine_print.hpp"
#include "target/backend.hpp"

#include <functional>
#include <optional>
#include <span>

namespace cross::native {

// A selected function, which a target optimizes, allocates, and frames.
struct FunctionLowering {
    SelectedFunction& selected;
    const hir::Module& module;
    const hir::Function& entity;
    const AbiEntry& abi;
    const Subtarget& subtarget;
    const CompilerOptions& options;
    const MachinePrinter& printer;
    Diagnostics& diagnostics;
    RegisterFile& file;
    const CallPreservation& own;
    // The bits that the result of a direct call holds, the rest being zero.
    std::function<unsigned(hir::FunctionId)> callee_width;
};

class FunctionBackend : public TargetBackend {
public:
    explicit FunctionBackend(const TargetFacts& facts) : facts_(facts) {}

    mir::RawModule lower_raw(const hir::Module&, const Subtarget&, Diagnostics&) const override { return {}; }
    std::optional<unsigned> call_transport(const hir::Module& module, const Subtarget& subtarget,
                                           const CompilerOptions& options, const hir::Function& callee) const override;
    std::vector<std::optional<std::string>> abi_endpoint_registers(const hir::Module& module,
                                                                   const Subtarget& subtarget,
                                                                   const hir::Function& function) const override;
    mir::AssemblyBundle emit_raw_assembly(const mir::RawModule& raw, const mir::ManagedModule& managed,
                                          const hir::Module& module, const Subtarget& subtarget,
                                          const CompilerOptions& options, Diagnostics& diagnostics) const override;
    bool prepare_managed(mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, Diagnostics& diagnostics) const override;
    machine::Module lower_machine(const mir::ManagedModule& managed_module, const hir::Module& hir_module,
                                  const Subtarget& subtarget, const CompilerOptions& options,
                                  Diagnostics& diagnostics) const override;
    std::optional<mir::ManagedAssembly> incremental_assembly(mir::ManagedModule& managed, hir::Module& hir_module,
                                                             const Subtarget& subtarget,
                                                             const CompilerOptions& options, DebugInfo& debug,
                                                             Diagnostics& diagnostics) const override;

protected:
    [[nodiscard]] virtual std::optional<SelectedFunction> select_function(
        const mir::ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
        const CompilerOptions& options, Diagnostics& diagnostics) const = 0;
    // The registers that the allocator gives a function under `abi`.
    [[nodiscard]] virtual RegisterFile register_file(const Subtarget& subtarget, const CompilerOptions& options,
                                                     const AbiEntry& abi) const = 0;
    // The passes that lower_function runs, for --print-machine-after.
    [[nodiscard]] virtual std::span<const MachinePassInfo> selected_passes() const = 0;
    // Optimizes and allocates a selected function and builds its frame. The
    // result is how many low bits of the function's result can be nonzero,
    // or none after a diagnostic.
    [[nodiscard]] virtual std::optional<unsigned> lower_function(FunctionLowering& lowering) const = 0;

    // Whether the final code of a function depends on the others'.
    [[nodiscard]] virtual bool shares_code(const CompilerOptions&) const { return false; }

    // Checks the manual, naked, and interrupt interfaces of a module.
    void validate_interfaces(const hir::Module& hir_module, const Subtarget& subtarget,
                             Diagnostics& diagnostics) const;

    // A parallel copy cycle without a free floating register needs a home.
    void reserve_exchange_slot(machine::Function&, const RegisterFile&, const CallPreservation&) const;

    // Verify colors, resolve variable locations and lower parallel copies.
    bool finish_allocation(machine::Function& function, RegisterFile& file,
        const hir::Function& entity, const AbiEntry& abi, const hir::Module& hir_module, const Subtarget& subtarget,
        const CompilerOptions& options, Diagnostics& diagnostics, unsigned frame_base,
        machine::TargetOpcodeId exchange_xor, const SelectConstraints& constraints) const;

    // Complete a word copy's temporary list once edge moves are in place.
    void assign_copy_registers(machine::Function& function, const RegisterFile& file,
        const hir::Module& module, const Subtarget& cpu, const CompilerOptions& options,
        machine::TargetOpcodeId transfer, unsigned first, unsigned end) const;

    const TargetFacts& facts_;

private:
    struct PrintedFunctions;

    std::optional<SelectedFunction> select_body(const mir::ManagedFunction& function,
                                                std::span<const sample::BlockCount> counts,
                                                const hir::Module& module, const Subtarget& subtarget,
                                                const CompilerOptions& options, Diagnostics& diagnostics) const;
    bool plan_dynamic_interfaces(const mir::ManagedModule& managed, hir::Module& module, const Subtarget& subtarget,
                                 const CompilerOptions& options) const;
    machine::Module lower_functions(const mir::ManagedModule& managed_module, const hir::Module& hir_module,
                                    const Subtarget& subtarget, const CompilerOptions& options,
                                    Diagnostics& diagnostics, PrintedFunctions* printed = nullptr) const;
};

// Whether direct calls of a function defined here may keep what its
// allocated body leaves unchanged: one that returns once and is not weak or
// naked, and that no other definition may replace, since it is static or the
// code is not position-independent.
[[nodiscard]] bool summarized(const hir::Function& entity, bool position_independent);

// The units that a call of the allocated `function` may change: what its
// body writes and what its own calls change, less the registers its frame
// saves, and always the target's scratch registers of calls. A cycle of
// floating PHI copies may go through any floating register the function's
// contract lets it write, since the copies are lowered after this.
[[nodiscard]] std::vector<machine::PhysicalRegisterId> written_registers(
    const machine::Function& function, const RegisterFile& file, const CallPreservation& own,
    const TargetFacts& facts);

} // namespace cross::native
