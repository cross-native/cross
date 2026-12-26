// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "backend/native/register_file.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "target/powerpc/selection.hpp"
#include "target/target.hpp"

namespace cross::powerpc {

void plan_frame_registers(machine::Function& function, const native::RegisterFile& file);
inline unsigned frame_scratch(const machine::Function& function) {
    return function.expansion_registers->front().value;
}
bool needs_fp(const machine::Function& function);
unsigned slot_base(const machine::Function& function, const machine::StackSlot& slot);
bool finalize_frame(SelectedFunction& selected, const hir::Function& entity, const AbiEntry& abi,
                    const native::CallPreservation& own,
                    OptimizationGoal goal, Diagnostics& diagnostics, bool& needs_scratch);

} // namespace cross::powerpc
