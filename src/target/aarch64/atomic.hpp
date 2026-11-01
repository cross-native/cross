// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"
#include "target/subtarget.hpp"

namespace cross::aarch64 {

void expand_atomics(machine::Function& function, const Subtarget& subtarget,
                    const CompilerOptions& options, const AbiEntry& abi,
                    Diagnostics& diagnostics);

} // namespace cross::aarch64
