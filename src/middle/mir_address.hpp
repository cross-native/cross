// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"
#include "middle/abi_value.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace cross::mir {

std::optional<std::pair<ValueId, UInt128>> constant_address_offset(
    const ManagedFunction& function, const hir::Module& module,
    const TargetInfo& target, ValueId id);

// Address rewrites use these pre-interned types while function passes
// share the group's HIR.
using BytePointers = std::unordered_map<std::uint32_t, hir::TypeId>;

std::optional<std::string> redundant_expression_key(
    const ManagedFunction& function, const hir::Module& hir_module, const ManagedValue& value);

class UseLists;
void step_integer_addresses(ManagedFunction& function, const hir::Module& module, const Subtarget& subtarget,
                            const BytePointers& byte_pointers, const UseLists& uses);

bool shared_across_blocks(const ManagedFunction& function, const hir::Module& hir_module,
                          const Subtarget& subtarget, const ManagedValue& value);

void eliminate_fully_redundant_expressions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const BytePointers& byte_pointers, const GroupEffects* call_effects = nullptr);

} // namespace cross::mir
