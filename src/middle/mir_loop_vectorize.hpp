// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_transform.hpp"

namespace cross::mir {

struct LaneReciprocal {
    std::uint64_t multiplier;
    unsigned shift;
};

[[nodiscard]] std::optional<LaneReciprocal> lane_reciprocal(std::uint64_t divisor, unsigned bits);

struct LoopInstructionBudget {
    unsigned growth;
    unsigned fetch;
};

struct SignTest {
    ValueId left;
    std::optional<ValueId> subtract;
    bool invert;
};

// A floating comparison that a sign-select instruction can test directly
// or, when finite and reassociable, by forming a difference.
[[nodiscard]] std::optional<SignTest> floating_sign_test(const ManagedFunction& f, const ManagedValue& condition,
                                                        bool fast);

[[nodiscard]] LoopInstructionBudget loop_instruction_budget(const Subtarget& subtarget,
                                                             const CompilerOptions& options);

// Scalar selects in the addresses of a packed byte-input map.
[[nodiscard]] bool interleaved_addresses(const ManagedFunction& f, const hir::Module& module,
                                         const Subtarget& target, const CanonicalLoop& loop,
                                         const UseLists& uses);

// Check a trial if-converted body against the same plans as the emitter.
[[nodiscard]] unsigned planned_map_lanes(
    const ManagedFunction& f, const hir::Module& m, const Subtarget& target,
    const CompilerOptions& options, const CanonicalLoop& loop, const ManagedModule& managed);

[[nodiscard]] bool vectorize_loop_maps(
    ManagedFunction& function, hir::Module& module, const Subtarget& target,
    const CompilerOptions& options, std::span<const CanonicalLoop> loops,
    const UseLists& uses, const ManagedModule& managed, bool wide_reductions = false);

} // namespace cross::mir
