// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"
#include "target/x86_64/instructions.hpp"
#include "target/x86_64/machine_description.hpp"

namespace cross::x86_64 {

machine::Instruction layout_step(const machine::Instruction& source, Opcode opcode);

machine::Instruction layout_branch(const machine::Instruction& source, machine::Operand target,
                                   machine::TargetOpcodeId condition = {});

} // namespace cross::x86_64
