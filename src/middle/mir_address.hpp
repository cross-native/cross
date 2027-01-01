// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "common/uint128.hpp"

#include <optional>
#include <utility>

namespace cross::mir {

std::optional<std::pair<ValueId, UInt128>> constant_address_offset(
    const ManagedFunction& function, const hir::Module& module,
    const TargetInfo& target, ValueId id);

} // namespace cross::mir
