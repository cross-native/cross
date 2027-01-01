// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace cross::mir {

void compact_effects(ManagedFunction& function);

bool is_effectful_value(const ManagedValue& value);

void forward_effects(ManagedFunction& function,
                     std::unordered_map<std::uint32_t, EffectId>& forwarded);

void replace_value_uses(ManagedFunction& function, ValueId from, ValueId to);

void reorder_blocks(ManagedFunction& function, const std::vector<BlockId>& order);

void eliminate_dead_stores(ManagedFunction& function);

void eliminate_dead_values(ManagedFunction& function,
                           const hir::Module& hir_module,
                           const floating::Environment& environment);

void remove_replaced_values(
    ManagedFunction& function,
    const std::unordered_set<std::uint32_t>& removed);

bool recover_scalar_slots(ManagedFunction& function, const hir::Module& module,
                          const Subtarget& cpu, const CompilerOptions& options);

bool uncross_cast(ManagedValue& value, const ManagedFunction& function, const hir::Module& module);

void propagate_trivial_copies(ManagedFunction& function, const hir::Module& module);

void factor_common_select_addends(ManagedFunction& function);

ValueId append_effectful_value(ManagedFunction& function, BlockId block, ManagedValue value);

} // namespace cross::mir
