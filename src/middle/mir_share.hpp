// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

namespace cross::mir {

// Shared routines originate in MIR. Every source function and its
// specializations keep the AST definition.
inline bool shared_operation(const hir::Function& f) {
    return !f.definition && f.ownership == hir::BodyOwnership::ManagedMir;
}

bool use_word_reciprocal(const Subtarget& cpu, const CompilerOptions& options);

void chain_effects(ManagedFunction& function);

void share_operations(ManagedModule& module, hir::Module& hir_module,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      Diagnostics& diagnostics);

} // namespace cross::mir
