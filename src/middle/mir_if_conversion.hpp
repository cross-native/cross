// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <cstdint>
#include <optional>
#include <unordered_map>
#include <unordered_set>

namespace cross::mir {

bool if_conversion_scalar_type(const hir::Module& hir_module,
                               hir::TypeId type);

bool safely_speculatable_for_if_conversion(
    const ManagedValue& value, const ManagedFunction& function,
    const hir::Module& hir_module);

void disconnect_block(ManagedFunction& function, ManagedBlock& block);

void absorb_linear_successor(
    ManagedFunction& function, BlockId owner_id, BlockId merge_id,
    std::unordered_map<std::uint32_t, EffectId>& forwarded);

enum class FieldLoadShape { Branch, Address, Values };

std::optional<FieldLoadShape> carried_field_shape(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const ManagedBlock& latch, ValueId condition, ValueId x, ValueId y,
    const ManagedValue& load, ValueId carried, bool keep_pointer);

// Combines the branches of `if (a && b)` and `if (a || b)`: OWNER branches
// to a block whose only predecessor it is and which computes a second
// condition and branches to OWNER's other successor or to a block of its
// own. That work then runs in OWNER under the if-conversion budget, loads
// only where dereferenceable_load allows them, and one branch tests both
// conditions; the common successor's phis must take one value from both
// paths into it. Under -ftree-reassoc, two comparisons of one integer with
// constants become one range test whatever their budget, as long as the
// second block does no other work than the budget allows. TESTS leaves only
// range tests, only those that take no case from a jump table, or only bit
// tests that one operation joins and that need no other work. Lineage: GCC
// tree-ssa-ifcombine.cc and tree-ssa-reassoc.cc
// optimize_range_tests, LLVM SimplifyCFG FoldBranchToCommonDest.
enum class CombinedTests { All, Ranges, LateRanges, Bits };

const ManagedValue* exchanged_pair(const ManagedFunction& function, const ManagedBlock& join);

bool if_convert_diamonds(
    ManagedFunction& function, const ManagedModule& managed, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const std::unordered_set<std::uint32_t>* owners = nullptr,
    bool hoisted_constants = false, bool price_size = false, bool packed_trial = false);

bool sink_load_choices(ManagedFunction& function, const ManagedModule& managed,
                       const hir::Module& module, const Subtarget& subtarget,
                       const CompilerOptions& options, bool convert, bool price_size);

bool combine_tests(ManagedFunction& function,
                   const hir::Module& hir_module,
                   const Subtarget& subtarget,
                   const CompilerOptions& options, CombinedTests tests);

} // namespace cross::mir
