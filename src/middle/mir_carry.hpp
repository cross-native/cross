// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"

#include <unordered_map>
#include <unordered_set>

namespace cross::mir {

struct CarryStep {
    ValueId left;
    ValueId right;
    ValueId input;
    ValueId output;
    bool subtract{};
    bool input_in_flags{};
    bool output_in_flags{};
};

// Two wrapped arithmetic results and their unsigned wrap comparisons can
// represent one sum/difference and one carry/borrow. Each step is selected
// at the final arithmetic result. Other group values are suppressed only
// where all their uses are covered by the recognition.
struct CarrySelection {
    std::unordered_map<std::uint32_t, CarryStep> steps;
    std::unordered_set<std::uint32_t> suppressed;
    std::unordered_set<std::uint32_t> between_steps;
};

CarrySelection recognize_carry_steps(
    const ManagedFunction& function, const hir::Module& hir, const Subtarget& subtarget,
    bool (*profitable)(const Subtarget&, unsigned, bool),
    bool (*preserves_flags)(const ManagedFunction&, const hir::Module&, const ManagedValue&));

} // namespace cross::mir
