// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <optional>
#include <span>
#include <vector>

namespace cross::mir {

// A constant that a call passes for a parameter, and its value when it is
// an integer.
struct KnownArgument {
    bool constant{};
    std::optional<UInt128> integer;
};

std::size_t estimated_instructions(const ManagedFunction& function, const hir::Module& hir_module,
                        const Subtarget& subtarget, const CompilerOptions& options,
                        std::span<const KnownArgument> arguments = {},
                        std::span<const ValueId> sequence = {},
                        std::span<std::optional<std::size_t>> block_costs = {},
                        bool inlined_parameters = false);

std::vector<BlockId> inline_call(ManagedFunction& caller, BlockId site,
                                 std::size_t position,
                                 const ManagedFunction& callee,
                                 const hir::Module& hir_module,
                                 std::span<const ValueId> removed_calls = {});

} // namespace cross::mir
