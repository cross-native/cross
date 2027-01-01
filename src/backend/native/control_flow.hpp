// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/machine_ir.hpp"

namespace cross::native {

// Names every block by its position in the function, as passes that index
// blocks by ID expect, and finds the predecessors again.
void number_blocks(machine::Function& function);

// Passes over the blocks of an allocated function whose branches test the
// result of a comparison right before them.

// Blocks that hold only an unconditional branch, as edges whose PHI copies
// vanished leave them, are bypassed: their predecessors branch to where they
// jump, and the remaining blocks are numbered densely in their order. A
// block that a source-visible label or a block address names stays.
bool thread_jumps(machine::Function& function);

struct BranchTests {
    // Whether an instruction only compares, for the branch after it.
    bool (*is_comparison)(const machine::Instruction& instruction){};
    // Makes a conditional branch test the opposite, in place of exchanging
    // its destinations.
    void (*invert)(machine::Instruction& branch){};
};

// Where a jump to a block that only compares and branches may take a copy of
// that test: where the copy falls through to one of its destinations, or
// from an entry to a deeper loop.
enum class TestPlacement { Fallthrough, NestedEntry, NestedEntryWithCompare };

// A copy that falls through saves a jump. At nested entries a separate
// branch gives the first test its own prediction history. Allow a second
// extra word only when the target opts in to copying the comparison too.
bool duplicate_tests(machine::Function& function, TestPlacement placement, const BranchTests& tests);

// Moves blocks so that more branches fall through, and with `speed` turns
// loops so that their tests come last.
void improve_fallthroughs(machine::Function& function, bool speed, const BranchTests& tests);

class DispatchPaths;

// Moves blocks that nothing falls into behind one that jumps to the first of
// them, as after the merge of a block that stood between. No block loses a
// fallthrough. Those that end in a copy of a dispatch need none.
void gain_fallthroughs(machine::Function& function, const DispatchPaths* dispatches = nullptr);

} // namespace cross::native
