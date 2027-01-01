// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <optional>
#include <vector>

namespace cross::mir {

std::vector<std::optional<BlockId>> value_definition_blocks(const ManagedFunction& function);

} // namespace cross::mir
