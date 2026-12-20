// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace cross::native {

// What a sequence of instructions costs on the subtarget: its cycles, by the
// -mtune latencies of its instructions, and its bytes.
struct SequenceCost {
    unsigned cycles{};
    unsigned bytes{};
};

// The costs that decide between a table and the ladder it would replace.
struct JumpTableCosts {
    // One ladder test whose case does not match.
    SequenceCost step;
    // The dispatch through a table with a zero base: the range check, the
    // table's address, the load of an entry, and the indirect branch.
    SequenceCost dispatch;
    // The part of `dispatch` that the range check takes.
    SequenceCost range_check;
    // Subtracting a nonzero base from the selector.
    SequenceCost rebase;
    // The branch of a landing block, which carries the values of one table
    // edge into a destination that merges them.
    SequenceCost landing;
    // Address and load for an indexed value, excluding the range check.
    SequenceCost lookup;
    // Variable shift and low-bit extraction, excluding the mask literal.
    SequenceCost bit_test;
    unsigned entry_bytes{};
    // The additional copy of a fallback PHI input when both a table entry
    // and the range check can reach the fallback.
    unsigned duplicated_copy_bytes{};
};

} // namespace cross::native
