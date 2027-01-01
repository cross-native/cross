// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

enum class CallTypeUse { Result, Input, Output, Variadic };

bool supported_call_type(const hir::Module& module, hir::TypeId type,
                         CallTypeUse use);

bool has_memory_intrinsics(const ManagedFunction& function);

} // namespace cross::mir
