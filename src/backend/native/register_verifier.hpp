// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "backend/native/register_file.hpp"

namespace cross::native {

using CopyLocation = std::variant<machine::Register, machine::StackSlotOperand>;
struct ParallelMove { CopyLocation to, from; };
struct ParallelSwap {
    std::size_t instruction{}, count{};
    machine::Register left, right;
    machine::TargetOpcodeId xor_opcode;
};
struct ParallelCopyStorage {
    // Bytes per physical unit. Wide register views may span several units.
    std::function<unsigned(machine::Register)> unit_bytes;
    std::vector<machine::Register> borrowed;
    bool reuse_dead_sources{};
};

[[nodiscard]] bool verify_parallel_copies(const machine::Function& function,
    const std::vector<ParallelMove>& moves, const std::vector<machine::Instruction>& code,
    const std::vector<ParallelSwap>& swaps, Diagnostics& diagnostics,
    const std::vector<CopyLocation>& temporaries = {}, const ParallelCopyStorage& storage = {});

struct AllocationVerification {
    SelectConstraints constraints;
    std::function<bool(machine::Register)> registerless;
    std::function<RegisterCandidate(machine::Register)> physical_span;
};

[[nodiscard]] bool verify_allocation(const machine::Function& function,
    const RegisterFile& file, const CallPreservation& own,
    const InstructionPredicate& is_phi, Diagnostics& diagnostics,
    const AllocationVerification& policy = {});

} // namespace cross::native
