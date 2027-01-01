// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"

namespace cross::x86_64 {

machine::Register x87_top();

machine::Register vector_scratch(unsigned index, machine::IntegerMode width);

struct X87EnvironmentChanges {
    bool precision;
    bool flush;
};

X87EnvironmentChanges x87_environment_changes(const machine::Instruction& operation,
                                              const Subtarget& subtarget,
                                              const CompilerOptions& options);

} // namespace cross::x86_64
