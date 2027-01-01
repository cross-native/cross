// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/register_file.hpp"
#include "middle/assembly.hpp"
#include "middle/naked.hpp"

namespace cross::native {

// Verify the architectural state at each entry and report peak stack use.
mir::StackUsage verify_naked(const mir::ManagedFunction&, const hir::Module&, const TargetInfo&,
                           const mir::EndpointRegisters&, Diagnostics&);

// A read of a bound register needs no register of its own until
// something writes the bound one. Operands that are tied to a result and
// those that cannot name the register keep their copy.
void read_bound_registers(machine::Function&, const RegisterFile&, const InstructionPredicate& is_phi);

} // namespace cross::native
