// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/register_file.hpp"

#include <span>

namespace cross::native {

enum class AllocationPriority { Weight, Degree };

// What a value that crosses calls costs in a register they clobber, a save
// and a restore at each call, against its frame home, a reload at each use:
// its uses and calls, and with Weight priority the summed block frequencies
// of its uses and calls and the highest frequency of a use.
struct CallSplitCosts {
    std::size_t uses{}, calls{};
    std::uint64_t use_weight{}, hottest_use{}, call_weight{};
};

struct AllocationPolicy {
    AllocationPriority priority{AllocationPriority::Weight};
    bool evict{};
    // With degree priority, a value that its color would split around its
    // calls takes a color that crosses them intact from neighbors whose
    // splits cost less (AllocationValue::split_weight).
    bool evict_splits{};
    bool implicit_spills{}; // The target emits accesses to uncolored values' homes.
    // With implicit spills, still keep values out of physical registers that
    // explicit operands hold live.
    bool physical_operands{};
    SelectConstraints constraints;
    bool enabled{true};
    InstructionPredicate is_phi;
    InstructionPredicate is_rematerializable;
    // The uses whose register an instruction's result preferably shares,
    // as an operation that copies one of them into its result first.
    std::function<std::vector<std::size_t>(const machine::Instruction&)> preferred_uses;
    std::function<unsigned(const DenseSet&, std::uint16_t)> save_cost;
    // Whether a value may cross its calls in a register they clobber.
    std::function<bool(const CallSplitCosts&)> call_split;
    // With degree priority, what splitting a value around the calls that
    // change a color costs, in the target's weighted frame accesses: the
    // colors that split it are tried cheapest first, and evict_splits takes
    // any color that costs less. Without it every split color costs the
    // value's split_weight, that of a color all its calls change.
    std::function<std::uint64_t(std::uint32_t, RegisterCandidate)> split_cost;
};
struct AllocationValue {
    std::vector<RegisterCandidate> candidates;
    std::vector<std::uint32_t> neighbors, affinities, backedges;
    std::vector<std::uint16_t> endpoints;
    std::vector<std::size_t> calls;
    DenseSet forbidden;
    // With Weight priority, `weight` sums the block frequencies of the
    // value's definitions and uses, `use_weight` of its uses, and
    // `call_weight` of the calls it crosses; `hottest_use` is the highest
    // frequency of a use.
    std::uint64_t weight{}, use_weight{}, call_weight{}, hottest_use{};
    // What splitting the value around the calls it crosses costs, in the
    // target's weighted frame accesses; zero when the target does not say.
    std::uint64_t split_weight{};
    std::size_t length{}, uses{};
    bool active{}, unspillable{};
};
struct AllocationCall {
    std::size_t block{}, instruction{};
    CallPreservation preservation;
};
struct CopyEndpoint {
    std::optional<std::uint32_t> value;
    std::uint32_t physical{};
};
struct AllocationMove { CopyEndpoint source, target; };
struct AllocationProblem {
    std::vector<AllocationValue> values;
    std::vector<AllocationCall> calls;
    MachineLiveness live;
    std::vector<std::vector<AllocationMove>> copies;
    std::vector<std::vector<std::size_t>> copies_of;
    [[nodiscard]] bool needs_call_split(std::uint32_t id, RegisterCandidate color, unsigned bits) const;
};
struct AllocationResult {
    bool valid{true};

};

[[nodiscard]] AllocationProblem build_allocation_problem(const machine::Function& function,
    const RegisterFile& file, const AllocationPolicy& policy,
    const std::vector<bool>& spilled = {}, const std::vector<bool>& unspillable = {});
[[nodiscard]] std::size_t color_registers(machine::Function& function,
    const RegisterFile& file, const CallPreservation& own, const AllocationPolicy& policy,
    const AllocationProblem& problem);
[[nodiscard]] AllocationResult allocate_registers(machine::Function& function,
    const RegisterFile& file, const CallPreservation& own, const AllocationPolicy& policy,
    Diagnostics& diagnostics);

[[nodiscard]] DenseSet mark_call_splits(machine::Function& function,
    const AllocationProblem& problem, std::span<const std::uint32_t> order = {});

// With `phi_copies_by_value`, the target orders the PHI copies of each edge
// by value, so that a PHI's result shares no cell with a value that another
// PHI of its block takes.
void color_home_slots(machine::Function& function, const machine::Function& memory,
    const std::vector<bool>& used, const InstructionPredicate& is_phi,
    bool phi_copies_by_value = false);

void add_callee_save(machine::Function& function, machine::Register saved,
    std::string name = {});

// Lower verified parallel copies before assembly emission. `swap` exchanges
// two registers, or returns no code for a pair it cannot exchange, whose
// cycle then passes through a register that `own` lets the function write.
using RegisterSwap = std::function<std::vector<machine::Instruction>(machine::Register,
    machine::Register, const machine::Instruction&)>;
[[nodiscard]] bool materialize_phi_copies(machine::Function& function, const RegisterFile& file,
    const CallPreservation& own, const InstructionPredicate& is_phi, const RegisterSwap& swap,
    Diagnostics& diagnostics);
void physicalize_registers(machine::Function& function);

} // namespace cross::native
