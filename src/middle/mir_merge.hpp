// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/raw_mir.hpp"

namespace cross::mir {

std::vector<bool> observable_functions(const ManagedModule&, const hir::Module&,
                                      const data::Module&, const RawModule&, const CompilerOptions&);
void merge_functions(ManagedModule&, hir::Module&, const std::vector<bool>&,
                     const Subtarget&, const CompilerOptions&);

} // namespace cross::mir
