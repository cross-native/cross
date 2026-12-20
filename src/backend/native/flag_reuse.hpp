// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

#include <functional>

namespace cross::native {

// Compare, Test and Zero define only flags. A two-register Compare is
// ordered, Test commutes, Zero compares the first input with zero.
// Result sets flags describing its first physical def.
// Transfer preserves flags but may leave the block before its last word.
// Phi emits nothing. Any physical copies must already be on the incoming edges.
enum class FlagEffect { Barrier, Preserve, Transfer, Phi, Compare, Test, Zero, Result };
enum class FlagRelation { Swapped, Result };

struct FlagReusePolicy {
    machine::Register flags;
    machine::TargetOpcodeId anchor;
    FlagEffect (*effect)(const machine::Instruction&);
    // Rewrite one condition on a trial copy. Reject unsupported readers.
    bool (*rewrite)(machine::Instruction&, FlagRelation);
    // Given the comparison that would disappear, price and select a
    // non-flag-setting form of an intervening Result, or decline.
    std::function<bool(machine::Instruction&, const machine::Instruction&)> neutralize{};
};

void reuse_flags(machine::Function& function, const FlagReusePolicy& policy);

} // namespace cross::native
