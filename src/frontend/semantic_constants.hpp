// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"

namespace cross {

// Eval-only bodies and opaque values disappear before runtime HIR. Check their
// source type boundaries independently of execution, including untaken branches.
// This deliberately does not decide whether an ordinary operation's effects
// can execute during translation; only the reached evaluator path does that.
bool source_constant_candidate(const Expr& expression);

} // namespace cross
