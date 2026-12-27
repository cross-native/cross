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
enum class TestPlacement { Fallthrough, NestedEntry };

// Copies such tests: each copy is one instruction longer than its jump and
// runs one fewer.
bool duplicate_tests(machine::Function& function, TestPlacement placement, const BranchTests& tests);

// Moves blocks so that more branches fall through, and with `speed` turns
// loops so that their tests come last.
void improve_fallthroughs(machine::Function& function, bool speed, const BranchTests& tests);

} // namespace cross::native
