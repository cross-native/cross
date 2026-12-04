// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/machine_transform.hpp"
#include "common/options.hpp"
#include "middle/machine_ir.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace cross::native {

// The test that ends a block when its terminator compares a register with a
// constant and branches on their equality.
struct EqualityBranch {
    machine::Register selector;
    // The constant, zero-extended from the selector's width.
    std::uint64_t value{};
    machine::BlockId truth;
    machine::BlockId falsity;
    // The block's instructions before its terminator, by index, that only
    // compute the test, such as a flag-setting compare or the constant.
    std::vector<std::size_t> test;
    // The comparison can read a wider view than the selector's virtual
    // register mode.
    unsigned comparison_bits{};

    [[nodiscard]] unsigned bits() const {
        return comparison_bits ? comparison_bits : selector.mode.bits;
    }
};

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
    unsigned entry_bytes{};
    // The additional copy of a fallback PHI input when both a table entry
    // and the range check can reach the fallback.
    unsigned duplicated_copy_bytes{};
};

struct JumpTablePolicy {
    std::function<std::optional<EqualityBranch>(const machine::Block&)>
        equality_branch;
    MachineInstructionPredicate emits_nothing;
    MachineInstructionPredicate is_phi;
    MachineBlockPredicate is_addressable;
    // The largest value the selector holds at the end of a ladder's first
    // block, when the target knows a bound below its width's.
    std::function<std::optional<std::uint64_t>(const machine::Block&,
                                               machine::Register)>
        selector_maximum;
    // A size allowance for copies that keeping the selector live through
    // the dispatch can introduce on the case paths.
    std::function<unsigned(machine::Register)> selector_copy_bytes;
    OptimizationGoal goal{OptimizationGoal::Speed};
    JumpTableCosts costs;
    // A target that keeps a benchmarked rule instead of comparing costs
    // takes only runs of at least this many tests of 0, 1, 2, ... in ladder
    // order whose destinations, the fallback included, are distinct blocks
    // without PHIs.
    std::optional<unsigned> benchmarked_minimum;
};

// A ladder is a chain of equality branches on one selector, each reached by
// the falsity edge of the one before, where every block after the first
// holds only its test. Each run of a ladder whose table the policy finds
// profitable becomes an indirect branch in the run's first block, through a
// new entry of `function.jump_tables`: its use and first operand are the
// selector, its second operand the table's index as an immediate, and its
// other operands its successors, the table's distinct destinations and the
// fallback a range check reaches. The run's other blocks become
// unreachable. An edge into a destination with PHIs gets a landing block
// that branches there and carries the edge's values; the range check takes
// over the fallback edge's. Returns whether it formed a table.
[[nodiscard]] bool form_jump_tables(machine::Function& function,
                                    const JumpTablePolicy& policy);

// The index of the table that a branch form_jump_tables made dispatches
// through, if `instruction` is one.
[[nodiscard]] std::optional<std::size_t> jump_table_index(
    const machine::Instruction& instruction);

} // namespace cross::native
