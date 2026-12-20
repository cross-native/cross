// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/dispatch.hpp"

#include "target/aarch64/machine.hpp"

#include <cstddef>
#include <string>

namespace cross {
struct CompilerOptions;
class Subtarget;
} // namespace cross

namespace cross::aarch64 {

[[nodiscard]] native::JumpTableCosts jump_table_costs(
    const Subtarget& subtarget, const CompilerOptions& options);

// Forms the jump tables that pay in `function` (native::form_jump_tables)
// and expands each dispatch into instructions, before register allocation.
bool form_jump_tables(machine::Function& function, const hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options);

// The assembler label of a function's jump table.
[[nodiscard]] std::string jump_table_label(const hir::Module& module,
                                           const machine::Function& function,
                                           std::size_t index);

struct CompactJumpTable {
    // When the targets span too much code, signed words reach them from
    // the dispatch's ADR instruction.
    std::optional<machine::BlockId> anchor;
    Opcode load{Opcode::LoadS32};
    unsigned bytes{};
};

[[nodiscard]] std::vector<CompactJumpTable> compact_jump_table_layout(
    const machine::Function& function, const Subtarget& subtarget, const CompilerOptions& options);

} // namespace cross::aarch64
