// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross {
struct TargetInfo;
}

namespace cross::mir {

[[nodiscard]] inline bool object_test(const ManagedValue& value) {
    return value.kind == ValueKind::Intrinsic && value.intrinsic == IntrinsicOperation::WithinObject;
}

// Decides every WithinObject test of FUNCTION, whose calls are inlined: a
// comparison where the pointer leads to an object of known size, and true
// elsewhere. Returns whether there was one.
bool decide_object_tests(ManagedFunction& function, const hir::Module& module, const TargetInfo& target);

} // namespace cross::mir
