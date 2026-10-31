// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

namespace cross::native {

template<class Emit>
void finish_function_code(bool emitted_code, Emit emit) {
    if (emitted_code) return;
    machine::Instruction trap;
    trap.kind = machine::InstructionKind::Trap;
    emit(trap);
}

} // namespace cross::native
