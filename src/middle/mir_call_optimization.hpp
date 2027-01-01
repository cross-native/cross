// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <cstdint>
#include <unordered_set>

namespace cross::mir {

std::unordered_set<std::uint32_t> infer_removable_functions(
    const ManagedModule& module, const hir::Module& hir_module,
    const CompilerOptions& options);

void eliminate_dead_removable_calls(
    ManagedFunction& function,
    const std::unordered_set<std::uint32_t>& removable);

} // namespace cross::mir
