// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>
#include <vector>

namespace cross::mir {

std::vector<CanonicalLoop> loops_with_entry_edges(
    const ManagedFunction& function, const LoopForest& forest);

bool rebase_fixed_columns(ManagedFunction& function, const hir::Module& module, const LoopForest& forest,
                          const Subtarget& subtarget, const BytePointers& byte_pointers);

bool factor_loop_address_bases(ManagedFunction& function,
                               const hir::Module& module,
                               const Subtarget& subtarget,
                               const CompilerOptions& options,
                               const LoopForest& forest,
                               const DominatorTree& dominators);

bool split_constant_address_indices(ManagedFunction& function,
                                    const hir::Module& hir_module,
                                    const CompilerOptions& options,
                                    std::optional<BlockId> only = {});

bool bias_loop_bases(ManagedFunction& function, const ManagedModule& managed, const hir::Module& module,
                     const Subtarget& subtarget, const CompilerOptions& options, const LoopForest& forest,
                     const DominatorTree& dominators);

} // namespace cross::mir
