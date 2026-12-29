// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_transform.hpp"

namespace cross::mir {

bool pack_loop_rows(ManagedFunction&, hir::Module&, const Subtarget&, const CompilerOptions&,
                    std::span<const CanonicalLoop> loops, const UseLists&);

bool pack_records(ManagedFunction&, hir::Module&, const Subtarget&, const CompilerOptions&,
                  std::span<const RecordRegisterPiece> returns);

} // namespace cross::mir
