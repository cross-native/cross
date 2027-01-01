// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

bool inline_enables_pack(const ManagedFunction& caller, BlockId block, std::size_t position,
                         const ManagedFunction& callee, hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options);

} // namespace cross::mir
