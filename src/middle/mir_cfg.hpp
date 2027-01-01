// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

bool fold_constant_branches(ManagedFunction& function);

void eliminate_unreachable_blocks(ManagedFunction& function);

} // namespace cross::mir
