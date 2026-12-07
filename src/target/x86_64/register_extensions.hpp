// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

namespace cross::x86_64 {

[[nodiscard]] bool writes_selected_dword(const machine::Instruction& instruction);
void reuse_register_extensions(machine::Function& function);

} // namespace cross::x86_64
