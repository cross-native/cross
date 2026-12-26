// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/powerpc/machine.hpp"
#include "middle/hir.hpp"

namespace cross::powerpc {

void select_final_words(machine::Function& function, const Subtarget& subtarget, bool debug,
                        Diagnostics& diagnostics, const AbiEntry& abi);
// At size goals functions of one section leave through each other's exits.
[[nodiscard]] bool shares_epilogues(const CompilerOptions& options);
void share_epilogues(machine::Module& module, const hir::Module& hir_module, const CompilerOptions& options);

} // namespace cross::powerpc
