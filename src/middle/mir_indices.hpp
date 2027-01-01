// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"

#include <optional>

namespace cross::mir {

std::optional<UInt128> unsigned_bound_in_block(
    const ManagedFunction& function, const hir::Module& hir_module,
    const DominatorTree& dominance, BlockId block, ValueId value,
    bool use_operand_width = false);

bool widen_index_additions(ManagedFunction& function,
                           const hir::Module& hir_module,
                           const CompilerOptions& options,
                           unsigned selected_bits,
                           bool use_operand_width);

bool fold_shifted_index_scales(ManagedFunction& function, const hir::Module& hir_module,
                               const Subtarget& subtarget, const CompilerOptions& options,
                               const BytePointers& byte_pointers);

bool expand_address_scales(ManagedFunction& function, const hir::Module& hir_module,
                           const Subtarget& subtarget,
                           const CompilerOptions& options,
                           const BytePointers& byte_pointers);

bool compare_high_words(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget);

bool fold_shifted_mask_tests(ManagedFunction& function,
                             const hir::Module& hir_module,
                             const Subtarget& subtarget);

} // namespace cross::mir
