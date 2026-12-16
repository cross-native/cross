// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace cross::native {

// A bounded forward DAG. Add edges in reverse instruction order so the
// remaining critical path at each user is known when visiting its inputs.
class ScheduleGraph {
public:
    static constexpr unsigned capacity = 64;

    void precede(unsigned before, unsigned after) {
        predecessors_[after] |= std::uint64_t{1} << before;
    }

    void dependence(unsigned producer, unsigned user, unsigned delay) {
        precede(producer, user);
        height_[producer] = std::max(height_[producer], delay + height_[user]);
    }

    // A suffix can contribute to height without being movable. Among
    // equally early, equally critical instructions prefer source order.
    template<class Earliest, class Issue>
    void schedule(unsigned count, Earliest earliest, Issue issue) const {
        std::uint64_t done = 0;
        for (unsigned step = 0; step < count; ++step) {
            unsigned best = count;
            unsigned time = 0;
            for (unsigned i = 0; i < count; ++i) {
                if ((done & (std::uint64_t{1} << i)) || (predecessors_[i] & ~done)) continue;
                const unsigned start = earliest(i);
                if (best == count || start < time || (start == time && height_[i] > height_[best])) {
                    best = i;
                    time = start;
                }
            }
            done |= std::uint64_t{1} << best;
            issue(best);
        }
    }

private:
    std::array<std::uint64_t, capacity> predecessors_{};
    std::array<unsigned, capacity> height_{};
};

} // namespace cross::native
