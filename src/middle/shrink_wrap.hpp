// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Shrink-wrapping runs a function's prologue on entry to the block that first
// needs the frame instead of at function entry, so paths that never need it,
// such as an early exit, skip the saves and their restores. The placement
// rules are target-independent; targets own the frame layout, the prologue
// and epilogue code, and frame uses the IR does not show.

#include "middle/machine_ir.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace cross::machine {

using InstructionPredicate = std::function<bool(const Instruction&)>;

// Blocks, indexed by ID, whose code needs the frame or a register it saves:
// a call; a stack-slot operand; a reference to a callee-saved register or to
// a register the frame program saves or sets up, directly or through an
// assignment; or a virtual register left in its frame home. A PHI, whose
// operands are (predecessor block, incoming register) pairs, copies at the
// end of each predecessor and counts there.
[[nodiscard]] std::vector<bool> frame_blocks(
    const Function& function, const InstructionPredicate& is_phi);

// Whether the prologue may run on entry to `block`: it is not the entry, it
// lies on no cycle, and it dominates every block reachable from it. Each path
// then runs the prologue at most once and before any of those blocks, and
// every exit reachable from it runs the epilogue. Blocks must be numbered
// densely by position and the entry must have no predecessor.
[[nodiscard]] bool valid_prologue_block(const Function& function,
                                        BlockId block);

// The block for a shrink-wrapped prologue (Chow; GCC shrink-wrap.cc, LLVM
// ShrinkWrap): the nearest common dominator of `needs_frame`, raised along
// the dominator tree until valid_prologue_block holds. Returns nullopt, which
// keeps the prologue at function entry, when that is the entry block or when
// every return runs after it.
[[nodiscard]] std::optional<BlockId> place_prologue(
    const Function& function, const std::vector<bool>& needs_frame);

// Blocks, indexed by ID, that run with the frame established: every block
// without shrink-wrapping, otherwise the blocks reachable from the prologue
// block and those unreachable from the entry.
[[nodiscard]] std::vector<bool> framed_blocks(const Function& function);

// Separate shrink-wrapping (GCC's -fshrink-wrap-separate): a preserved
// register that the frame program saves and restores (a component) is saved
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
    std::function<bool(PhysicalRegisterId)> separable;
    // The references that reach what the save of a register keeps
    // (FrameComponent::covers), the register itself included.
    std::function<std::vector<Register>(PhysicalRegisterId)> covers;
    // The low bits of a register that the function keeps for its callers
    // (FrameComponent::kept_bits); unset or zero, all that its save
    // transfers.
    std::function<std::uint16_t(PhysicalRegisterId)> kept_bits;
    // PHIs, which stay first in their blocks.
    InstructionPredicate is_phi;
    // The frequencies count instructions instead (a size goal), and the
    // program's epilogue, which the returns share, restores once.
    bool size{};
    // What each save or restore instruction costs besides its runs, in the
    // frequencies' units, so that a placement that adds code must save at
    // least that many runs per instruction it adds.
    std::uint64_t instruction_weight{};
};

// Moves components out of the frame program into the blocks that need them
// where the frequencies (by block ID) favor it, and records them in
// FrameInfo::components. Returns whether the function changed.
bool wrap_components_separately(Function& function,
                                const std::vector<std::uint64_t>& frequency,
                                const ComponentRules& rules);

// For each block, by ID, the indices in FrameInfo::components of the
// components saved on entry to it; empty for unreachable blocks.
[[nodiscard]] std::vector<std::vector<std::size_t>> component_entry_states(
    const Function& function);

// Empty when the frame instructions inside blocks save and restore exactly
// the function's components: on every path each is saved before anything
// reads or changes a register it covers, restored only where no value lives
// in them, never saved or restored twice in a row, and restored before every
// return and tail call; otherwise a description of the first violation.
[[nodiscard]] std::string invalid_components(const Function& function);

// Before allocation: when the entry block makes no call and ends in a
// conditional branch, a parameter that lives across a call below one of its
// successors is copied into a new virtual register at the top of that
// successor, and the uses that successor dominates read the copy. The
// original then needs no call-preserved register and the entry block can
// stay outside a shrink-wrapped frame (GCC's prepare_shrink_wrap sinks the
// same copies after allocation). `splittable` selects the parameter
// definitions a target can copy; each copy's register takes a copy of the
// original's spill home. Returns whether the function changed.
bool split_entry_parameters(Function& function,
                            const InstructionPredicate& splittable,
                            const InstructionPredicate& is_phi);

// Before allocation: a parameter that the entry block's first call reads as
// an argument and that lives after the call is copied into a new virtual
// register just before the call, and every later use reads the copy. The
// original then ends at the call and can stay in its argument register,
// with no move back into it for the call. Returns whether the function
// changed.
bool split_call_arguments(Function& function,
                          const InstructionPredicate& splittable);

} // namespace cross::machine
