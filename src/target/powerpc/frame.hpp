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

inline constexpr unsigned frame_scratch = 12;
bool needs_fp(const machine::Function& function);
unsigned slot_base(const machine::Function& function, const machine::StackSlot& slot);
bool finalize_frame(SelectedFunction& selected, const hir::Function& entity, const AbiEntry& abi,
                    OptimizationGoal goal, Diagnostics& diagnostics, bool& needs_scratch);

} // namespace cross::powerpc
