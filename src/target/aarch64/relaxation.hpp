// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

namespace cross::aarch64 {

void invert_branch(machine::Instruction& branch);
void relax_branches(machine::Function& function, std::int64_t jump_reach = 1 << 27);

} // namespace cross::aarch64
