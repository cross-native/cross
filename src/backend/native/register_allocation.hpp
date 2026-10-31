// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/register_file.hpp"

#include <unordered_set>

namespace cross::native {

struct AllocationProblem;

enum class AllocationPriority { Weight, Degree };

struct AllocationPolicy {
    AllocationPriority priority{AllocationPriority::Weight};
    bool evict{};
    bool home{};
    SelectConstraints constraints;
    std::function<void(AllocationProblem&)> implicit_boundaries;
    bool enabled{true};
    InstructionPredicate is_phi;
    InstructionPredicate is_rematerializable;
    std::function<unsigned(const DenseSet&, std::uint16_t)> save_cost;
    std::function<bool(std::size_t, std::size_t)> call_split;
};
struct AllocationValue {
    std::vector<RegisterCandidate> candidates;
    std::vector<std::uint32_t> neighbors, affinities, backedges;
    std::vector<std::uint16_t> endpoints;
    std::vector<std::size_t> calls;
    DenseSet forbidden, call_forbidden;
    std::uint64_t weight{};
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

[[nodiscard]] std::unordered_set<std::uint32_t> mark_home_call_splits(machine::Function& function,
    const RegisterFile& file, const MachineLiveness& live, const InstructionPredicate& is_phi);

void color_home_slots(machine::Function& function, const machine::Function& memory,
    const std::vector<bool>& used, const InstructionPredicate& is_phi, bool elide_unused);

void add_callee_save(machine::Function& function, machine::Register saved,
    std::string name = {});

// Lower verified parallel copies before assembly emission.
using RegisterSwap = std::function<std::vector<machine::Instruction>(machine::Register,
    machine::Register, const machine::Instruction&)>;
[[nodiscard]] bool materialize_phi_copies(machine::Function& function, const RegisterFile& file,
    const InstructionPredicate& is_phi, const RegisterSwap& swap, Diagnostics& diagnostics);
void physicalize_registers(machine::Function& function);

} // namespace cross::native
