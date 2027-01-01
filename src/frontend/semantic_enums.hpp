// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "frontend/semantic.hpp"
#include "frontend/evaluation_task.hpp"

#include <memory>
#include <optional>

namespace cross {

using EnumInitializerPreparation = ContinuationQuery<void(std::unique_ptr<Expr>&)>;

EvaluationTask<bool> evaluate_enumerations_async(Program& program, Diagnostics& diagnostics,
    std::size_t first, const EnumInitializerPreparation& prepare,
    std::optional<Program::EnumerationPosition> through = {});

bool evaluate_enumerations(Program& program, Diagnostics& diagnostics, std::size_t first = 0,
                           const EnumInitializerPreparation& prepare = {},
                           std::optional<Program::EnumerationPosition> through = {});

void materialize_enumerators(Program& program, Diagnostics& diagnostics);

} // namespace cross
