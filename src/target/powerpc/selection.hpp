// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_selector.hpp"
#include "common/diagnostic.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/mir.hpp"
#include "target/subtarget.hpp"

#include <cstdint>
#include <optional>
#include <vector>

namespace cross::powerpc {

using native::SelectedFunction;

// Selects managed MIR into PowerPC Machine IR.
[[nodiscard]] std::optional<SelectedFunction> select_function(
    const mir::ManagedFunction& function, const hir::Module& hir_module, const Subtarget& subtarget,
    const CompilerOptions& options, Diagnostics& diagnostics);

} // namespace cross::powerpc
