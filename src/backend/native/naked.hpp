// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/assembly.hpp"
#include "middle/naked.hpp"

namespace cross::native {

// Verify the architectural state at each entry and report peak stack use.
mir::StackUsage verify_naked(const mir::ManagedFunction&, const hir::Module&, const TargetInfo&,
                           const mir::EndpointRegisters&, Diagnostics&);

} // namespace cross::native
