// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "common/diagnostic.hpp"
#include "middle/machine_ir.hpp"

namespace cross::x86_64 {

machine::ImmediateOperand x87_literal(machine::ImmediateOperand data);

// After operand selection, while conditional copies still belong to
// individual edges and before making branches into fallthroughs.
void allocate_x87_stack(machine::Function& function,
    const std::vector<std::optional<machine::StackSlotId>>& homes);
bool verify_x87_stack(const machine::Function& function, unsigned inputs, Diagnostics& diagnostics);

} // namespace cross::x86_64
