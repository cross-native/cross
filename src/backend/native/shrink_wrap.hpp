// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include "middle/shrink_wrap.hpp"

namespace cross::native {

// Separate shrink-wrapping (GCC's -fshrink-wrap-separate): a preserved
// register or group that the frame program saves and restores is saved
// instead on entry to the head of each region of blocks that needs it and
// restored before the terminator of each block that leaves the region, when
// the estimated frequencies of those blocks, with a weight for each save
// and restore instruction, add up to less than the prologue's and its
// exits'. Each region is headed by the nearest common dominator of the
// connected blocks that it covers, or by a dominator of that block,
// whichever head makes its saves and restores cheapest. A block
// needs a component when an instruction in it reads or writes what the
// component keeps, directly or through an assignment, a call in it changes
// that (a clobber, or a preserved view narrower than what the function
// keeps of the register) or keeps a value there across it, or a value
// lives there into or out of the block. A region has one head, which every
// edge into it enters, lies in the framed blocks, and is left only through
// blocks whose successors all lie outside it and whose return, branch, or
// conditional branch reads no covered register; a block that traps or
// never returns may end it, a tail call may not.
struct ComponentRules {
    // Whether the frame program's save of a register may move into blocks.
    std::function<bool(machine::PhysicalRegisterId)> separable;
    // The references that reach what the save of a register keeps
    // (FrameComponent::covers), the register itself included.
    std::function<std::vector<machine::FrameRegisterView>(machine::PhysicalRegisterId)> covers;
    // The low bits of a register that the function keeps for its callers
    // (FrameComponent::kept_bits); unset or zero, all that its save
    // transfers.
    std::function<std::uint16_t(machine::PhysicalRegisterId)> kept_bits;
    // Prepare a target save or restore for use with the body stack state.
    // By default it is used as-is. Return false to keep the group pinned.
    std::function<bool(machine::Instruction&)> prepare_transfer;
    // Additional target-selected tail transfers (must_tail is always checked).
    machine::InstructionPredicate is_tail;
    // PHIs, which stay first in their blocks.
    machine::InstructionPredicate is_phi;
    // The frequencies count instructions instead (a size goal), and the
    // program's epilogue, which the returns share, restores once.
    bool size{};
    // What each save or restore instruction costs besides its runs, in the
    // frequencies' units, so that a placement that adds code must save at
    // least that many runs per instruction it adds.
    std::uint64_t instruction_weight{};
    // A pinned entry may use local registers before its first block.
    // Separate only saves that bridge a weaker callee contract.
    bool call_clobbers_only{};
};

// Moves components out of the frame program into the blocks that need them
// where the frequencies (by block ID) favor it, and records them in
// FrameInfo::components. Returns whether the function changed.
bool wrap_components_separately(machine::Function& function,
                                const std::vector<std::uint64_t>& frequency,
                                const ComponentRules& rules);

// Use sampled counts when available, otherwise the static estimate.
// Size goals count save and restore instructions.
bool wrap_components_separately(machine::Function& function, bool size,
                                ComponentRules rules);

// Treat the complete frame as one component. Keep the existing
// placement unless balanced regions around all frame uses cost less.
bool wrap_frame_regions(machine::Function& function, std::vector<bool> needs,
                        bool size, const ComponentRules& rules);

} // namespace cross::native
