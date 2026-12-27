// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/machine_transform.hpp"
#include "middle/hir.hpp"
#include "middle/machine_ir.hpp"

namespace cross::native {

// How a target's branches reach the other part of a split function.
struct PartitionPolicy {
    // Conditional branches reach the other part, as x86-64's rel32 forms
    // do; otherwise each goes through a jump in its own part.
    bool long_conditional_branches{};
    // The instructions of a jump into the other part, with its delay slot.
    std::size_t jump_size{1};
    MachineInstructionPredicate is_phi;
    // Instructions without code beside coalesced copies, such as markers.
    MachineInstructionPredicate emits_nothing;
    // Blocks that stay in the hot part, such as those with source labels.
    MachineBlockPredicate stays;
    // Relocations that an object file completes in pairs within a section,
    // as a MIPS REL HI16 takes its addend's low half from a LO16 against the
    // same symbol: the symbol of the first half an instruction's code has,
    // and that of the second half.
    std::function<const machine::SymbolOperand*(const machine::Instruction&)> first_half;
    std::function<const machine::SymbolOperand*(const machine::Instruction&)> second_half;
};

// Whether a function may have a cold part: not naked, cold, in a section
// or COMDAT group the source names, or holding patch sites.
[[nodiscard]] bool may_partition(const machine::Function& function,
                                 const hir::Function& entity);

// -freorder-blocks-and-partition: the blocks other than the entry that the
// profile counts put at zero, including tiny inferred remainders with
// enough traffic on both sides, form the cold part after every hot block, except
// a region of them, connected by edges, that holds no more instructions
// than the jumps that would reach it. Each part holds a second half of a
// paired relocation for each of its first halves: where the hot part lacks
// one, the first never-run block in layout order that has one stays hot,
// and where the cold part lacks one, the block with the first half does. A
// conditional branch into the other part goes through a block of its own
// part that jumps there, shared by the branches into a block without PHIs,
// unless the target's conditional branches reach the other part; an edge
// from the hot part into a block with PHIs goes through a new cold block, so
// that its copies run in the cold part. Returns whether the function has a
// cold part. Without a profile, only paths that require taking an unlikely
// edge identified by a hint or cold call are candidates.
bool partition_cold_blocks(machine::Function& function,
                           const PartitionPolicy& policy);

} // namespace cross::native
