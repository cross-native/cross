// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cross::mir {

std::vector<std::pair<BlockId, BlockId>> field_base_entries(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& cpu, const LoopForest& forest, const DominatorTree& dom);

std::optional<BlockId> guard_loop_entry(ManagedFunction& function,
                                        const hir::Module& hir_module,
                                        const floating::Environment& environment,
                                        const CanonicalLoop& loop,
                                        const DominatorTree& dominators,
                                        const std::unordered_map<std::uint32_t, ValueId>& loaded = {});

bool move_loop_invariants(ManagedFunction& function,
                          const ManagedModule& module,
                          const hir::Module& hir_module,
                          const Subtarget& subtarget,
                          const CompilerOptions& options,
                          std::span<const CanonicalLoop> input_loops,
                          const GroupEffects* group_effects = nullptr);

} // namespace cross::mir
