// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>
#include <vector>

namespace cross::mir {

bool fold_constant_branches(ManagedFunction& function);

void eliminate_unreachable_blocks(ManagedFunction& function);

std::vector<bool> reachable_blocks(
    const ManagedFunction& function,
    std::optional<BlockId> edge_owner = std::nullopt,
    std::optional<BlockId> ignored_successor = std::nullopt,
    bool preserve_labels = false);

bool expose_floating_branch_conditions(ManagedFunction& function,
                                       const hir::Module& module,
                                       FunctionAnalysisManager& analyses);

void keep_successor(ManagedFunction& function, ManagedBlock& block, bool second);

std::optional<ValueId> phi_value_from(const ManagedValue& phi,
                                      BlockId predecessor);

bool remove_idle_code(ManagedFunction& function, const hir::Module& module, const CompilerOptions& options);

bool thread_boolean_phi_branch_once(ManagedFunction& function, const ManagedModule& module,
                                    const hir::Module& hir_module, const Subtarget& subtarget,
                                    const CompilerOptions& options, bool move_phis = false);

bool thread_boolean_phi_branches(ManagedFunction& function, const ManagedModule& module,
                                 const hir::Module& hir_module, const Subtarget& subtarget,
                                 const CompilerOptions& options);

} // namespace cross::mir
