// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/machine_pass.hpp"
#include "middle/machine_ir.hpp"

#include <functional>
#include <span>
#include <utility>
#include <unordered_map>

namespace cross {
struct CompilerOptions;
namespace native {
struct RegisterFile;
struct RankedEndpoint;
struct CallPreservation;
}
}

namespace cross::aarch64 {

bool clustered_load(const machine::Function& function, const machine::Block& block, std::size_t index);

struct LanePacking {
    const Subtarget& subtarget;
    unsigned colors;
    bool strict;
    bool size_goal;
};

bool pack_lanes(machine::Function& function, const LanePacking& policy);

// The passes that optimize_selected runs, for --print-machine-after.
[[nodiscard]] std::span<const native::MachinePassInfo> selected_passes();

// The Machine IR passes between selection and register allocation: copy
// propagation, redundant expressions and loads, dead definitions, jump
// tables, and loop constants, using the allocatable register file.
using ResultWidth = std::function<unsigned(hir::FunctionId)>;

unsigned optimize_selected(machine::Function& function, const hir::Module& module,
                           const Subtarget& subtarget, const CompilerOptions& options,
                           const native::RegisterFile& file, const native::CallPreservation& own,
                           const native::MachinePassObserver& observer, Diagnostics& diagnostics,
                           const ResultWidth& callee_width);

// Allow a fixed argument register to carry state returned on a back edge.
void prefer_call_recurrences(machine::Function& function,
                             std::unordered_map<std::uint32_t, std::vector<native::RankedEndpoint>>& endpoints);

// Control flow after PHI copies: blocks that only jump are bypassed, the
// blocks are laid out, and loops that test at the top rotate.
void optimize_allocated(machine::Function& function, const CompilerOptions& options,
                        const Subtarget& subtarget, bool naked);

// Reuse the flags of a condition the branch alone reads after PHI copies.
void fold_condition_branches(machine::Function& function);

// After final word selection, reuse intact integer comparisons across edges.
void reuse_integer_flags(machine::Function& function);

// After physicalization, omit full-width copies of an identical GPR value.
void elide_redundant_copies(machine::Function& function, bool speed);

} // namespace cross::aarch64
