// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_analysis.hpp"

#include <array>
#include <functional>

namespace cross::mir {

// Free registers before each operation, or across it for calls.
struct FieldRegisterRoom {
    std::vector<std::array<unsigned, 2>> free;
    std::function<std::array<unsigned, 2>(ValueId)> weight;
};
[[nodiscard]] FieldRegisterRoom field_register_room(
    const ManagedFunction& function, const hir::Module& module,
    const Subtarget& subtarget, const CompilerOptions& options);

// Promote the fields of an automatic object observed by a call.
bool promote_call_fields(ManagedFunction& function, const ManagedModule& managed,
                         const hir::Module& module, const Subtarget& subtarget,
                         const CompilerOptions& options, const GroupEffects& effects);

} // namespace cross::mir
