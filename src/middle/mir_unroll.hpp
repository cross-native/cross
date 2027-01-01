// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir.hpp"
#include "middle/mir_analysis.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace cross::mir {

struct UnrollLoopPattern {
    CanonicalLoop loop;
    BlockId body;
    BlockId backedge;
    BlockId exit;
    std::vector<BlockId> body_blocks;
    std::vector<ValueId> body_values;
    ValueId index;
    ValueId bound;
    std::vector<ValueId> phis;
    std::vector<ValueId> header_values;
    // The bound may be negative, and no pass runs then.
    bool signed_bound{};
};

std::optional<UnrollLoopPattern> find_unrollable_loop(
    const ManagedFunction& function, const hir::Module& hir_module,
    const CanonicalLoop& loop, const std::vector<std::optional<BlockId>>& definitions,
    const TargetInfo* vector_target = nullptr, bool signed_bound = false);

bool ordinary_load_kind(ValueKind kind);

struct UnrollPrice {
    unsigned body;
    unsigned control;
    unsigned parallel;
    unsigned budget;
    unsigned trips;
    bool exact;
    unsigned fetch;
    unsigned visits;
    unsigned issue;
    unsigned indirect;
    unsigned test;
    unsigned guard_trips;
    unsigned ordered_slots;
    unsigned paired_loads;
    std::optional<std::pair<unsigned, unsigned>> short_trips;

    unsigned chain{}, interval{};

    bool guard_group(unsigned factor, bool folded_scale) const {
        if (exact || factor <= 2 || factor > issue || indirect < test) return false;
        // The early test avoids entering the group on a short call. Putting
        // the update in the latch can leave a scaled contribution there
        // instead of hoisting it. Charge one issue slot per group and keep
        // the ordinary entry when the recurring issue cost wins.
        // When an indexed add absorbs the scale, there is no separate
        // shift to protect. Use the ordinary estimate for nested loops.
        const auto count = folded_scale ? trips : guard_trips;
        return count / factor <= test + std::min(indirect, issue - 1U);
    }

    unsigned deferred_loads(unsigned factor) const {
        // Another complete issue wave leaves its dependent reads behind.
        const unsigned excess = factor - std::min(factor, std::max(issue, factor / 2));
        return parallel && indirect >= test && excess >= factor / 2
            ? excess * indirect : 0U;
    }

    unsigned group_work(unsigned factor) const {
        const auto work = factor * body;
        if (chain) {
            // Independent iterations cover a load-to-use chain with
            // useful work on both pipes. Charge only the remaining gap.
            const auto covered = std::min(chain, factor * interval);
            return work + control + (chain - covered) * issue;
        }
        if (!ordered_slots) return work + control - (factor - 1U) * parallel;
        // The ordered arithmetic bounds the body. Count loop control once
        // per group so that increasing an already paired group can still
        // earn the induction update and branch it removes.
        return std::max(work, factor * ordered_slots) + control - factor / 2 * paired_loads;
    }

    unsigned short_path(unsigned count, unsigned factor) const {
        const auto groups = count / factor;
        const auto tail = count % factor;
        if (factor == 1) return test + count * group_work(1);
        // Both entries prepare the rounded limit and the group induction.
        // The guard skips the group body, but can keep that setup live.
        const auto entry = test + 2U;
        return entry + groups * (group_work(factor) + deferred_loads(factor)) +
               test + tail * group_work(1);
    }

    bool pays_exact(unsigned factor, unsigned incumbent) const {
        if ((factor - 1U) > budget / body) return false;
        const auto execution = [&](unsigned lanes) {
            return trips / lanes * (group_work(lanes) + deferred_loads(lanes)) +
                   trips % lanes * group_work(1);
        };
        const auto before = execution(incumbent);
        const auto after = execution(factor);
        const auto throughput = fetch * visits;
        const auto growth = (factor - incumbent) * body;
        return after < before && before - after >= (growth + throughput - 1U) / throughput;
    }

    bool pays(unsigned factor, bool guarded) const {
        const unsigned smaller = factor / 2;
        const unsigned groups = trips / factor;
        if ((factor - 1U) > budget / body) return false;
        // At factor one the scalar loop already exists. The first grouped
        // loop adds a complete body and its entry into the scalar cleanup.
        const unsigned copies = smaller == 1 ? factor : factor - smaller;
        const unsigned growth = copies * body;
        const auto throughput = fetch * visits;
        const auto fetch_cost = (growth + throughput - 1U) / throughput;
        if (short_trips) {
            // The mean alone hides calls that skip the main group and
            // calls that run most of their work in the scalar cleanup.
            const auto [first, last] = *short_trips;
            std::int64_t saved = 0;
            for (unsigned count = first; count <= last; ++count) {
                saved += static_cast<std::int64_t>(short_path(count, smaller));
                saved -= static_cast<std::int64_t>(short_path(count, factor));
            }
            return saved >= (last - first + 1U) * fetch_cost;
        }
        if (!groups) return false;
        const unsigned saved = groups * (2 * group_work(smaller) - group_work(factor));
        // A short guarded call needs only the test of the original bound.
        // Normal entry also prepares the rounded limit and the group state.
        const unsigned entry = smaller == 1 ? (guarded ? test : control + 1U) : 0U;
        const unsigned short_entry = guarded ? test : 0U;
        const unsigned tail = exact ? trips % factor : (factor - 1U) / 2U;
        return saved + short_entry >= entry + tail * control + groups * deferred_loads(factor) +
                                      fetch_cost;
    }
};

UnrollPrice price_unroll(const ManagedFunction& function, const hir::Module& module,
                         const Subtarget& subtarget, const CompilerOptions& options,
                         const UnrollLoopPattern& loop,
                         std::span<const sample::BlockCount> counts,
                         const DominatorTree& dom, bool nested);

void unroll_loops(ManagedFunction& function,
                  const hir::Module& hir_module,
                  const CompilerOptions& options,
                  const Subtarget& subtarget,
                  const LoopForest& forest, const DominatorTree& dom,
                  std::span<const sample::BlockCount> counts, std::uint64_t growth_threshold);

} // namespace cross::mir
