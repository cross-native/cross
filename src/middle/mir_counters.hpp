// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <cstdint>
#include <optional>
#include <span>

namespace cross::mir {

bool select_unit_induction_exits(
    ManagedFunction& function, const hir::Module& hir_module,
    std::span<const CanonicalLoop> loops);

bool test_counters_for_equality(ManagedFunction& function, const hir::Module& hir_module,
                                const Subtarget& subtarget, const CompilerOptions& options,
                                const LoopForest& forest);

bool count_passes_down(ManagedFunction& function,
                       const hir::Module& hir_module,
                       std::span<const CanonicalLoop> loops, bool zero_branch,
                       const floating::Environment& environment);

bool count_byte_walks(ManagedFunction& function, const hir::Module& module,
                      const Subtarget& cpu, const CompilerOptions& options,
                      const LoopForest& forest);

void coalesce_equivalent_inductions(ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    std::span<const CanonicalLoop> loops,
                                    bool compact = true,
                                    bool derive_scaled = false);

std::optional<std::uint64_t> affine_phi_offset(
    const ManagedFunction& function, ValueId value_id, ValueId phi,
    std::uint64_t maximum_offset);

bool rebalance_unsigned_add_recurrences(
    ManagedFunction& function, const hir::Module& hir_module,
    const CompilerOptions& options, const UseLists& use_lists);

bool rebalance_recurrence_expressions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    std::span<const CanonicalLoop> loops);

} // namespace cross::mir
