// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Discriminators for line tables and sample profiles, and the block counts
// that a sample profile (-fprofile-sample-use) gives a function.

#include "middle/mir.hpp"

#include <cstdint>
#include <vector>

namespace cross::mir {

// Gives the code of each block a discriminator that tells it from the other
// blocks of its function on the same written line, in block order: zero in
// the first block, then one, two, and so on, counted apart within each
// inlined call. The function's declaration line starts at one, as code
// placed at the function's own location, such as its prologue, has zero.
// The line table writes them (-g) and sample_block_counts reads a profile by
// them, so both number the same MIR alike.
void assign_discriminators(ManagedModule& module);

// The execution count of each block of `function`, by position, from the
// module's sample profile: a block counts the largest count among the keys
// of its values and terminator, a value of inlined code reading the record
// of its call, and infer_block_counts gives the blocks without one theirs.
// Empty without a profile or a record of the function.
[[nodiscard]] std::vector<std::uint64_t> sample_block_counts(
    const ManagedModule& module, const ManagedFunction& function,
    const hir::Module& hir_module);

} // namespace cross::mir
