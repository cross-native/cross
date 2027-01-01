// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/x86_64/native_backend.hpp"

namespace cross::x86_64 {

const machine::ImmediateOperand* rematerialized_immediate(
    const machine::Function& function, machine::Register value);

bool is_rematerialized_zero_vector(
    const machine::Function& function,
    machine::Register value);

} // namespace cross::x86_64
