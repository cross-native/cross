// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_address.hpp"
#include "middle/mir_analysis.hpp"
#include "middle/mir_transform.hpp"

namespace cross::mir {

bool inline_enables_pack(const ManagedFunction& caller, BlockId block, std::size_t position,
                         const ManagedFunction& callee, hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options);

bool peel_packed_loop(ManagedFunction& function, hir::Module& module,
                      const Subtarget& subtarget, const CompilerOptions& options,
                      const ConstantObjects* objects, const BytePointers& byte_pointers,
                      const LoopForest& forest, const DominatorTree& dominators,
                      bool native);

bool if_convert_vectorizable_loops(ManagedFunction& function, const ManagedModule& managed,
                                   const hir::Module& hir_module,
                                   const Subtarget& subtarget,
                                   const CompilerOptions& options);

} // namespace cross::mir
