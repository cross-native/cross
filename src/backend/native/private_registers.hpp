// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_call_liveness.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <limits>
#include <span>

namespace cross::native {

// One register bank of a planned private interface. Count save/restore
// pairs in the definition and spill/reload pairs at its direct calls.
template<std::size_t N>
struct PreservationChoice {
    using RegisterMask = std::bitset<N>;
    struct FixedCharge {
        RegisterMask registers;
        std::uint64_t runs;
        std::size_t spare;
    };
    std::array<std::uint64_t, N + 1> cost{};
    std::array<std::size_t, N> rank{};
    std::size_t kept{};

    // Rank the registers nested calls leave alone ahead of those that
    // would need saving around a call, in the target's allocation order.
    template<class Demand>
    void price(unsigned own_need, RegisterMask unavailable,
               std::span<const mir::CallSite> sites, Demand demand) {
        auto next = rank.begin();
        for (const bool changed : {false, true})
            for (std::size_t reg = 0; reg < N; ++reg)
                if (unavailable[reg] == changed) *next++ = reg;

        std::uint64_t runs = 0;
        for (const auto& site : sites) runs += site.frequency;
        runs = std::max<std::uint64_t>(runs, 1);
        const auto available = static_cast<unsigned>(N - unavailable.count());
        for (unsigned trial = 0; trial <= N; ++trial) {
            const unsigned own_free = available > trial ? available - trial : 0;
            const unsigned saves = (own_need > own_free ? own_need - own_free : 0) +
                                   (trial > available ? trial - available : 0);
            cost[trial] = runs * saves;
            for (const auto& site : sites) {
                const unsigned need = demand(site);
                if (need > trial) cost[trial] += site.frequency * (need - trial);
            }
        }
    }

    // A fixed caller may also have to save an incoming register that
    // the private function frees. Prefer fewer keeps on speed ties.
    std::size_t choose(bool size_goal, std::span<const FixedCharge> charges = {}) const {
        std::size_t result = 0;
        std::uint64_t best = std::numeric_limits<std::uint64_t>::max();
        RegisterMask free;
        free.set();
        for (std::size_t trial = 0; trial <= N; ++trial) {
            auto total = cost[trial];
            for (const auto& charge : charges)
                total += charge.runs * std::min((free & charge.registers).count(), charge.spare);
            if (total < best || (total == best && size_goal)) {
                best = total;
                result = trial;
            }
            if (trial < N) free.reset(rank[trial]);
        }
        return result;
    }
};

} // namespace cross::native
