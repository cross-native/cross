// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>

namespace cross::mir {

std::optional<UInt128> unsigned_bound_in_block(
    const ManagedFunction& function, const hir::Module& hir_module,
    const DominatorTree& dominance, BlockId block, ValueId value,
    bool use_operand_width = false);

} // namespace cross::mir
