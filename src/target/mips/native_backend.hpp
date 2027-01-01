// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/dispatch.hpp"

#include "backend/native/machine_print.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"
#include "middle/mir.hpp"
#include "middle/assembly.hpp"
#include "target/subtarget.hpp"

#include <cstdint>
#include <optional>
#include <string>

namespace cross { class TargetBackend; }
namespace cross::native {
class DebugInfo;
}

namespace cross::mips {

[[nodiscard]] native::JumpTableCosts jump_table_costs(
    const Subtarget& subtarget, const CompilerOptions& options, unsigned address_bits);

// The ELF ABI tag an ABI model requests through `elf_abi_tag`, which model
// loading checks against the target's tags. Default keeps the tag the object
// writer derives from the triple.
enum class ElfAbiTag : std::uint8_t { Default, Eabi32 };
[[nodiscard]] ElfAbiTag elf_abi_tag(const AbiEntry& abi);

// The SVR4 abicalls code model of a compilation (-mabicalls, which -fpic
// and -fpie imply): none, position-independent code, which reaches every
// symbol through the GOT, or -mno-shared code of an executable with 32-bit
// addresses, which reaches the symbols it defines directly.
enum class PicModel : std::uint8_t { None, Pic, Executable };
[[nodiscard]] PicModel pic_model(const Subtarget& subtarget,
                                 const CompilerOptions& options);

// Classified channels for the pressure model; unknown boundaries reserve
// every scratch channel.
[[nodiscard]] std::optional<std::vector<std::string_view>> interface_registers(
    const mir::ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options);

// Resolve record parameter storage with the same ABI plan as selection.
bool lower_record_parameter_storage(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options);

bool lower_register_record_values(mir::ManagedFunction& function, hir::Module& module,
                                   const Subtarget& subtarget, const CompilerOptions& options,
                                   Diagnostics& diagnostics);

bool lower_register_record_arguments(mir::ManagedFunction& function, hir::Module& module,
                                     const Subtarget& subtarget, const CompilerOptions& options,
                                     Diagnostics& diagnostics);

// The dynamic ABI (doc/spec.md, "Dynamic ABI"): a dynamic function that only
// direct calls reach, outside call cycles, receives each integer parameter
// in a register that suits its body (hir::Function::dynamic_registers).
// Callees are planned before their callers. A parameter the body reads after
// a call that changes every register its ABI does not preserve (one to a
// registered, external, or indirect callee) arrives in s0-s7, which the
// function then changes without restoring them (inferred clobbers); one that
// the body passes to a call or returns arrives in that call's register or the
// result register; the others take a0-a3, then t4-t9 and v0-v1, all of which
// allocation colors. Words travel sign-extended. Callers place arguments by
// the same layout and learn what the callee changes from its exact clobber
// summary, so planning needs -fipa-ra, MIPS III, and code without abicalls,
// whose calls need t9.
bool plan_dynamic_interfaces(const mir::ManagedModule& managed, hir::Module& module,
                             const Subtarget& subtarget, const CompilerOptions& options);

// The private side of a mandatory tail call with a fixed interface takes its
// registered interface where its own transport cannot meet the other side:
// a private caller whose fixed callee keeps less or needs more incoming
// stack, and a private callee that returns elsewhere than its fixed caller.
void adopt_tail_contracts(const mir::ManagedModule& managed, hir::Module& module,
                          const Subtarget& subtarget, const CompilerOptions& options);

// The instructions that a call spends passing the arguments and result of
// `callee` through the interface that selection gives it.
[[nodiscard]] std::optional<unsigned> call_transport(const hir::Module& module,
                                                     const hir::Function& callee,
                                                     const Subtarget& subtarget,
                                                     const CompilerOptions& options);

[[nodiscard]] std::optional<mir::ManagedAssembly> incremental_managed_assembly(
    const TargetBackend&, mir::ManagedModule&, hir::Module&, const Subtarget&,
    const CompilerOptions&, native::DebugInfo&, Diagnostics&);

[[nodiscard]] machine::Module lower_managed_machine(
    const mir::ManagedModule& managed, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    Diagnostics& diagnostics);

[[nodiscard]] mir::ManagedAssembly emit_managed_machine_assembly(
    machine::Module& module, const mir::ManagedModule& managed,
    const hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, Diagnostics& diagnostics,
    native::DebugInfo* debug = nullptr);

// Opcode names from machine_opcodes.def and GPR and FPR names.
[[nodiscard]] native::MachineNames machine_names();

} // namespace cross::mips
