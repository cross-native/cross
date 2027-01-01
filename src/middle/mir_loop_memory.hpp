// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_transform.hpp"

namespace cross::mir {

CallRegisterRoom call_register_room(const ManagedFunction& function, const hir::Module& module,
                                    const Subtarget& subtarget, const CompilerOptions& options);

bool promote_loop_stores(const ManagedModule& module, ManagedFunction& function,
                         const hir::Module& hir_module, const Subtarget& subtarget,
                         const CompilerOptions& options,
                         const GroupEffects* effects);

bool promote_loop_loads(ManagedFunction& function, const ManagedModule& module,
                        const hir::Module& hir_module, const Subtarget& subtarget,
                        const CompilerOptions& options, const GroupEffects* group_effects);

bool forward_indexed_phi_loads(ManagedFunction& function, const ManagedModule& managed,
                               const hir::Module& module,
                               const Subtarget& subtarget, const CompilerOptions& options);

} // namespace cross::mir
