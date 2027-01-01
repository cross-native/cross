// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

bool verify_function(const ManagedFunction& function, const hir::Module& hir_module,
                     Diagnostics& diagnostics);

} // namespace cross::mir
