// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"

namespace cross::mir {

bool reduce_affine_address_inductions(
    ManagedFunction& function, const hir::Module& hir_module,
    const Subtarget& subtarget, const CompilerOptions& options,
    const LoopForest& forest, const BytePointers& byte_pointers);

} // namespace cross::mir
