// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>

namespace cross::mir {

bool slp_operation(const ManagedValue& value, const hir::Module& module);

bool same_slp_operation(const ManagedValue& left,
                        const ManagedValue& right);

const VectorWidthEntry* slp_width(const Subtarget& subtarget);

bool vectorize_constant_stores_for_size(ManagedFunction& function, hir::Module& module,
                                        const Subtarget& subtarget, const CompilerOptions& options);

bool vectorize_slp(ManagedFunction& function, hir::Module& hir_module,
                   const Subtarget& subtarget, const LoopForest& forest,
                   const CompilerOptions& options, bool native,
                   std::optional<BlockId> only = std::nullopt);

} // namespace cross::mir
