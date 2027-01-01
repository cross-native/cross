// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"

namespace cross {

bool expand_evaluation(Program& program, Diagnostics& diagnostics, bool opportunistic);

EvaluationTask<void> validate_static_assertion_async(Program& program, Diagnostics& diagnostics,
    const StaticAssertDecl& assertion, const FunctionDecl* caller = nullptr,
    const LayoutQuery* size_of = nullptr, const LayoutQuery* align_of = nullptr);

} // namespace cross
