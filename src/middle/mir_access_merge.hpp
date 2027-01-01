// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

// Loads in address order if a join reads exactly the stored bits in native order.
[[nodiscard]] std::vector<ValueId> native_load_pieces(ManagedFunction& function, hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options, BlockId block, ValueId root);

} // namespace cross::mir
