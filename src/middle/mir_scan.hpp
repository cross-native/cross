// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>
#include <vector>

namespace cross::mir {

struct ZeroScan {
    CanonicalLoop loop;
    ValueId index;
    ValueId initial_index;
    ValueId bound;
    ValueId index_next;
    ValueId base;
    ValueId load;
    ValueId invariant;
};

std::optional<ZeroScan> find_zero_scan(
    const ManagedFunction& function, const hir::Module& hir_module,
    const CanonicalLoop& loop,
    const std::vector<std::optional<BlockId>>& definitions,
    const UseLists& uses);

bool widen_zero_scan(ManagedFunction& function, hir::Module& module, const Subtarget& subtarget,
                     const CompilerOptions& options, const ZeroScan& p);

} // namespace cross::mir
