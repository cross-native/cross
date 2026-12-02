// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/raw_mir.hpp"

namespace cross {
class Diagnostics;
class Subtarget;
class TargetBackend;
struct CompilerOptions;

namespace machine { struct Module; }
namespace hir {
class Module;
}
namespace mir {
struct ManagedModule;
}

namespace native {

class DebugInfo;

// Verification failures are fatal even in a speculative size observation.
struct CacheVerificationFailure { std::string function; };

bool prepare_machine_assembly(machine::Module&, const TargetBackend&, const hir::Module&,
                              const Subtarget&, const CompilerOptions&, Diagnostics&);

mir::ManagedAssembly finish_machine_pipeline(
    machine::Module module, const TargetBackend& backend, const mir::ManagedModule& managed_module,
    const hir::Module& hir_module, const Subtarget& subtarget, const CompilerOptions& options,
    DebugInfo& debug, Diagnostics& diagnostics);

// Architecture-independent production path. A target supplies selection,
// legality, allocation policy, and assembly printing through TargetBackend;
// the common driver owns structural verification and the standalone audit.
[[nodiscard]] mir::ManagedAssembly run_machine_pipeline(
    const TargetBackend& backend, mir::ManagedModule& managed_module,
    hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, DebugInfo& debug,
    Diagnostics& diagnostics);

} // namespace native
} // namespace cross
