// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "backend/native/register_file.hpp"
#include "common/options.hpp"
#include "middle/hir.hpp"
#include "target/powerpc/machine.hpp"
#include "target/powerpc/selection.hpp"
#include "target/target.hpp"

namespace cross::powerpc {

bool plan_frame_registers(machine::Function& function, native::RegisterFile& file, Diagnostics& diagnostics);
inline unsigned frame_base(const machine::Function& function) {
    const auto& anchor = function.frame.cfa_anchor_register;
    return anchor ? anchor->value : frame_pointer;
}
inline unsigned frame_scratch(const machine::Function& function) {
    return function.expansion_registers->front().value;
}
unsigned slot_base(const machine::Function& function, const machine::StackSlot& slot);
bool finalize_frame(SelectedFunction& selected, const hir::Function& entity, const AbiEntry& abi,
                    const native::CallPreservation& own,
                    OptimizationGoal goal, Diagnostics& diagnostics, bool& needs_scratch);

} // namespace cross::powerpc
