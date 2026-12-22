// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/powerpc/machine.hpp"

namespace cross::powerpc {

void select_final_words(machine::Function& function, bool debug, Diagnostics& diagnostics, bool chain);

} // namespace cross::powerpc
