// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"

#include <span>

namespace cross::mir {

bool profitable_loop_rotation(const ManagedFunction& function,
                              const ManagedModule& module, const hir::Module& hir_module,
                              const Subtarget& subtarget, const CompilerOptions& options,
                              const NaturalLoop& loop, std::span<const ValueId> guard,
                              unsigned live_outs, unsigned carried_copies);

bool copy_loaded_loop_test(ManagedFunction& function, const ManagedModule& module,
                                  const hir::Module& hir_module, const Subtarget& subtarget,
                                  const CompilerOptions& options, const BytePointers& byte_pointers,
                                  const GroupEffects* effects);

void simplify_rotated_loop(ManagedFunction& function,
                                 const hir::Module& hir_module,
                                 const Subtarget& subtarget,
                                 const CompilerOptions& options, bool size_goal);

} // namespace cross::mir
