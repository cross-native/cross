// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

namespace cross::aarch64 {

void relax_branches(machine::Function& function);

} // namespace cross::aarch64
