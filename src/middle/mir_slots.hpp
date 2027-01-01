// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <vector>

namespace cross::mir {

bool optimizable_slot(const ManagedFunction& function, SlotId slot);

std::vector<bool> mir_reachable_blocks(const ManagedFunction& function);

} // namespace cross::mir
