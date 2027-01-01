// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/target_facts.hpp"

#include <cstddef>
#include <cstdint>

namespace cross::native {

// Labels inside a function's final words are immediate operands; this bit
// marks those that relaxation adds.
inline constexpr std::uint64_t island_label_bit = std::uint64_t{1} << 63;

// What relaxation needs to know of a target: how far its jump reaches, and of
// any other branch the reach (zero if it is none), the operand that holds its
// destination, and its inversion. Words take four bytes unless the target
// gives the most that each can take.
struct BranchRelaxation {
    std::int64_t jump_reach{};
    std::int64_t (*reach)(machine::TargetOpcodeId opcode){};
    std::size_t (*target_index)(machine::TargetOpcodeId opcode){};
    void (*invert)(machine::Instruction& branch){};
    std::int64_t (*bytes)(const machine::Instruction& word){};
};

// Makes every branch of final words reach its destination: a conditional
// branch skips a jump instead, and a jump goes through others on the way.
void relax_branches(machine::Function& function, const TargetFacts& facts, const BranchRelaxation& target);

} // namespace cross::native
