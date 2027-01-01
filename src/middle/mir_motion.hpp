// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <cstdint>

namespace cross::mir {

bool hoist_successor_expressions(ManagedFunction& function, const hir::Module& hir_module,
                                 const Subtarget& subtarget, const CompilerOptions& options);

bool sink_partially_dead_stores(ManagedFunction& function, const hir::Module& hir_module,
                                const Subtarget& subtarget, const CompilerOptions& options,
                                const GroupEffects* effects);

bool distribute_floating_operations(ManagedFunction& function, const ManagedModule& managed,
                                    const hir::Module& module,
                                    const Subtarget& subtarget, const CompilerOptions& options,
                                    std::uint64_t save_budget = 0);

} // namespace cross::mir
