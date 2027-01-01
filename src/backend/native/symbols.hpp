// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/options.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"

#include <cstdint>
#include <string>

namespace cross::native {

// Whether a function's code lies in a section named after its link name.
[[nodiscard]] bool own_section(const hir::Function& entity, const CompilerOptions& options);

// Whether another module's definition may replace the entity at run time.
[[nodiscard]] bool preemptible(const hir::Function& entity, const CompilerOptions& options);
[[nodiscard]] bool preemptible(const hir::Object& entity, const CompilerOptions& options);

// Whether `symbol` is reached through the GOT: preemptible symbols of
// position-independent code.
[[nodiscard]] bool reaches_through_got(const hir::Module& module, const CompilerOptions& options,
                                       const machine::SymbolOperand& symbol);

// The label of the cell that holds a patchable value.
[[nodiscard]] std::string patch_cell_label(std::uint32_t identity, std::string_view prefix = ".L");

} // namespace cross::native
