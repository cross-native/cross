// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/function_backend.hpp"

namespace cross::powerpc {

constexpr native::JumpTableCosts table_costs() {
    return {{2, 8}, {12, 32}, {2, 8}, {1, 4}, {1, 4}, {6, 16}, {2, 8}, 4, 4};
}

std::string table_label(const hir::Module& module, const machine::Function& function, std::size_t index);
std::span<const native::MachinePassInfo> selected_passes();
void optimize_selected(native::FunctionLowering& lowering);
void optimize_allocated(machine::Function& function, const CompilerOptions& options);
void share_tails(machine::Function& function, bool speed);
void elide_copies(machine::Function& function);
void fold_updates(machine::Function& function);
void branch_on_outcomes(machine::Function& function);
unsigned multiplier_bits(const Subtarget& subtarget);
bool schedule_values(native::FunctionLowering& lowering);
void schedule_words(machine::Function& function, const Subtarget& subtarget);
void reuse_integer_flags(machine::Function& function);

} // namespace cross::powerpc
