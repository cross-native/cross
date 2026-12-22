// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_transform.hpp"

namespace cross::mir {

struct LoopInstructionBudget {
    unsigned growth;
    unsigned fetch;
};

[[nodiscard]] LoopInstructionBudget loop_instruction_budget(const Subtarget& subtarget,
                                                             const CompilerOptions& options);

// Check a trial if-converted body against the same plans as the emitter.
[[nodiscard]] unsigned planned_map_lanes(
    const ManagedFunction& f, const hir::Module& m, const Subtarget& target,
    const CompilerOptions& options, const CanonicalLoop& loop);

[[nodiscard]] bool vectorize_loop_maps(
    ManagedFunction& function, hir::Module& module, const Subtarget& target,
    const CompilerOptions& options, std::span<const CanonicalLoop> loops, const UseLists& uses);

} // namespace cross::mir
