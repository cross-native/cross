// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <optional>

namespace cross {

inline constexpr std::uint64_t branch_certain = std::uint64_t{1} << 20;
inline constexpr unsigned static_loop_iterations = 8;

// Destination IDs keep the estimate independent of branch inversion and layout.
struct BranchPrediction {
    std::uint32_t truth;
    std::uint32_t falsity;
    std::uint64_t taken;
    // An explicit hint or a path to cold code in an unsampled group.
    bool hinted{};
    friend bool operator==(const BranchPrediction&, const BranchPrediction&) = default;
};

inline std::uint64_t apply_branch_probability(std::uint64_t count, std::uint64_t odds) {
    return count / branch_certain * odds + count % branch_certain * odds / branch_certain;
}

inline std::uint64_t combine_branch_probabilities(std::uint64_t first, std::uint64_t second) {
    const auto yes = first * second;
    const auto no = (branch_certain - first) * (branch_certain - second);
    return (yes * branch_certain + (yes + no) / 2) / (yes + no);
}

} // namespace cross
