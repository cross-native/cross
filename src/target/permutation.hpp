// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/subtarget.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace cross {

// Targets propose exact realizations of the given mask. Compare issue work
// including any extra instructions (literal loads, destructive copies).
struct PermutationChoice {
    const Subtarget& target;
    std::optional<PermutationRecipe> best{};

    void offer(std::span<const PermutationStep> steps, unsigned extra = 0) {
        unsigned issue = extra;
        for (const auto& step : steps) {
            if (!target.has_instruction(step.instruction)) return;
            issue += std::max(1U, target.instruction_cost(step.instruction).issue);
        }
        if (!best || issue < best->issue)
            best = PermutationRecipe{{steps.begin(), steps.end()}, issue};
    }
    void offer(std::initializer_list<PermutationStep> steps, unsigned extra = 0) {
        offer(std::span(steps), extra);
    }
};

// Table lookups and byte shuffles use the same little-endian byte numbering.
// Bytes contributed by the other source are zero so the results can be ORed.
template<unsigned Bytes = 16>
inline std::array<std::uint8_t, Bytes> permutation_bytes(const LanePermutation& q, unsigned source) {
    std::array<std::uint8_t, Bytes> mask{};
    const auto bytes = q.element_bits / 8;
    for (unsigned i = 0; i < q.count(); ++i)
        for (unsigned j = 0; j < bytes; ++j)
            mask[i * bytes + j] = static_cast<std::uint8_t>(q.lanes[i] / q.count() == source
                ? (q.lanes[i] % q.count()) * bytes + j : 255);
    return mask;
}

} // namespace cross
