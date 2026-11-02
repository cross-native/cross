// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <cstddef>
#include <string>

namespace cross {
struct CompilerOptions;
class Subtarget;
} // namespace cross

namespace cross::aarch64 {

// Forms the jump tables that pay in `function` (native::form_jump_tables)
// and expands each dispatch into instructions, before register allocation.
bool form_jump_tables(machine::Function& function, const hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options);

// The assembler label of a function's jump table.
[[nodiscard]] std::string jump_table_label(const hir::Module& module,
                                           const machine::Function& function,
                                           std::size_t index);

} // namespace cross::aarch64
