// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <optional>

namespace cross::mir {

// Indices in the managed module. Only combine routines already selected
// for the same format, processor and placement domain.
struct SharedArithmetic {
    std::optional<std::size_t> add, subtract, multiply, divide, pack;
    std::optional<hir::FunctionId> widen, narrow;
};

bool prefer_small_arithmetic(const Subtarget& cpu);
void combine_arithmetic(ManagedModule& module, const hir::Module& hir, const SharedArithmetic& group,
                        const Subtarget& cpu, const CompilerOptions& options, Diagnostics& diagnostics);

} // namespace cross::mir
