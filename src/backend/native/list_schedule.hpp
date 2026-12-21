// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <span>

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

    // The target describes register effects as sets of storage units
    // (or SSA names) and supplies any additional ordering constraints.
    template<class Op, class Latency, class Ordered>
    static ScheduleGraph build(std::span<const Op> ops, Latency latency, Ordered ordered) {
        ScheduleGraph graph;
        for (unsigned j = static_cast<unsigned>(ops.size()); j-- > 0;) {
            const auto& b = ops[j];
            auto reads = b.reads;
            for (unsigned i = j; i-- > 0;) {
                const auto& a = ops[i];
                if (const auto reaching = a.writes & reads) {
                    graph.dependence(i, j, latency(a, b, reaching));
                    reads &= ~a.writes;
                }
                if (((a.reads | a.writes) & b.writes) || ordered(a, b)) graph.precede(i, j);
            }
        }
        return graph;
    }

    // A suffix can contribute to height without being movable. Among
    // equally early, equally critical instructions prefer source order.
    template<class Earliest, class Issue, class Fits>
    bool schedule(unsigned count, Earliest earliest, Issue issue, Fits fits) const {
        std::uint64_t done = 0;
        for (unsigned step = 0; step < count; ++step) {
            unsigned best = count;
            unsigned time = 0;
            for (unsigned i = 0; i < count; ++i) {
                if ((done & (std::uint64_t{1} << i)) || (predecessors_[i] & ~done)) continue;
                if (!fits(i)) continue;
                const unsigned start = earliest(i);
                if (best == count || start < time || (start == time && height_[i] > height_[best])) {
                    best = i;
                    time = start;
                }
            }
            if (best == count) return false;
            done |= std::uint64_t{1} << best;
            issue(best);
        }
        return true;
    }

private:
    std::array<std::uint64_t, capacity> predecessors_{};
    std::array<unsigned, capacity> height_{};
};

// Compact virtual register identities for a short SSA region. Include
// live-through values even when no instruction in the region names them.
template<unsigned Banks>
class SchedulePressure {
public:
    using Mask = std::uint64_t;
    using Counts = std::array<unsigned, Banks>;

    Mask value(unsigned id, unsigned bank) {
        unsigned i = 0;
        while (i < size_ && ids_[i] != id) ++i;
        if (i == ids_.size()) return 0;
        if (i == size_) {
            ids_[size_++] = id;
            banks_[bank] |= Mask{1} << i;
        }
        return Mask{1} << i;
    }

    // A use beyond the region keeps a result live past the last local
    // reader. Work backwards to get the incoming set and original peaks.
    template<class Op>
    bool prepare(std::span<const Op> ops, Mask out, Counts available, Counts scratch) {
        // Values live throughout the region interfere with all its
        // results in either order. Above capacity, constrain the active
        // set to the file and do not increase the total peak.
        auto through = out;
        for (const auto& op : ops) through &= ~(op.reads | op.writes);
        live_ = out;
        const auto account = [&] {
            for (unsigned b = 0; b < Banks; ++b) {
                const auto n = static_cast<unsigned>(std::popcount(live_ & banks_[b]));
                if (static_cast<unsigned>(std::popcount(live_ & banks_[b] & ~through)) > available[b]) return false;
                limits_[b] = std::max(limits_[b], n);
            }
            return true;
        };
        if (!account()) return false;
        for (Mask m = out; m; m &= m - 1) ++uses_[index(m)];
        for (auto i = ops.rbegin(); i != ops.rend(); ++i) {
            if (i->writes & ~live_) return false;
            live_ = (live_ & ~i->writes) | i->reads;
            if (!account()) return false;
            for (Mask m = i->reads; m; m &= m - 1) ++uses_[index(m)];
        }
        // Allow one extra temporary only while the peak fits entirely
        // in call-clobbered registers. Otherwise preserve the peak.
        for (unsigned b = 0; b < Banks; ++b)
            if (limits_[b] < scratch[b]) ++limits_[b];
        return true;
    }

    bool fits(Mask reads, Mask writes) const {
        const auto after = next(reads, writes);
        for (unsigned b = 0; b < Banks; ++b)
            if (static_cast<unsigned>(std::popcount(after & banks_[b])) > limits_[b]) return false;
        return true;
    }

    void issue(Mask reads, Mask writes) {
        live_ = next(reads, writes);
        for (Mask m = reads; m; m &= m - 1) --uses_[index(m)];
    }

private:
    static unsigned index(Mask m) { return static_cast<unsigned>(std::countr_zero(m)); }

    Mask next(Mask reads, Mask writes) const {
        Mask live = live_ | writes;
        for (Mask m = reads; m; m &= m - 1)
            if (uses_[index(m)] == 1) live &= ~(m & -m);
        return live;
    }

    unsigned size_{};
    std::array<unsigned, 64> ids_, uses_{};
    std::array<Mask, Banks> banks_{};
    Mask live_{};
    Counts limits_{};
};

} // namespace cross::native
