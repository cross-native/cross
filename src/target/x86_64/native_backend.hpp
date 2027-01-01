// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/dispatch.hpp"

#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir.hpp"
#include "middle/mir_transform.hpp"
#include "middle/assembly.hpp"
#include "target/target.hpp"
#include "target/subtarget.hpp"
#include "target/x86_64/dynamic_abi_plan.hpp"
#include "target/x86_64/manual_abi_plan.hpp"

#include <optional>
#include <string>

namespace cross::native {
class DebugInfo;
}

namespace cross::x86_64 {

[[nodiscard]] native::JumpTableCosts jump_table_costs(
    const Subtarget& subtarget, const CompilerOptions& options);

// Resolve record parameter storage with the same ABI plan as selection.
// The instructions that a call spends passing the arguments and result of
// `callee` through its ABI's stable interface.
[[nodiscard]] std::optional<unsigned> call_transport(const hir::Module& module,
                                                     const hir::Function& callee,
                                                     const Subtarget& subtarget);

bool lower_register_record_arguments(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options,
                                     Diagnostics& diagnostics);

bool lower_register_record_values(mir::ManagedFunction& function, hir::Module& module,
                                   const DynamicAbiPlans& dynamic_plans, const Subtarget& subtarget,
                                   const CompilerOptions& options, Diagnostics& diagnostics,
                                   std::vector<mir::RecordRegisterPiece>& returns);

bool lower_record_parameter_storage(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options);

// Legalize verified target-independent managed MIR into x86-64 Machine IR.
// Every virtual register receives a stable spill home as a correctness
// fallback. When f.register-allocation is enabled, liveness/interference
// allocation assigns
// eligible integer, floating, and fixed-vector values to caller-clobbered or
// ABI-preserved registers, with call splitting, cross-ABI bridge saves, and
// finalized unwind-aware frames.
machine::Module lower_managed_machine(const mir::ManagedModule& managed,
                                      const hir::Module& hir_module,
                                      const ManualAbiPlans& manual_plans,
                                      const DynamicAbiPlans& dynamic_plans,
                                      const Subtarget& subtarget,
                                      const CompilerOptions& options,
                                      Diagnostics& diagnostics,
                                      const mir::ManagedFunction* only = nullptr);

// Whether argument `index` of a managed call, a record, can be read from
// memory as the call starts: its ABI places it on the stack, or passes the
// address of a record that the callee copies itself.
bool reads_record_argument(const hir::Module& hir_module, const Subtarget& subtarget,
                           const mir::ManagedValue& call, std::size_t index);

// Finalize frames and print GNU/LLVM integrated-assembler compatible AT&T
// syntax, one entry per function. The driver lays out these entries, raw
// naked functions, and data in emission order.
mir::ManagedAssembly emit_managed_machine_assembly(machine::Module& module,
                                          const hir::Module& hir_module,
                                          const ManualAbiPlans& manual_plans,
                                          const DynamicAbiPlans& dynamic_plans,
                                          const Subtarget& subtarget,
                                          const CompilerOptions& options,
                                          Diagnostics& diagnostics,
                                          native::DebugInfo* debug = nullptr);

} // namespace cross::x86_64
