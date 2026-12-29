// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/aarch64/instructions.hpp"
#include "target/permutation.hpp"

namespace cross::aarch64 {

inline std::optional<PermutationRecipe> lane_permutation(const Subtarget& target, const LanePermutation& q) {
    using I = Instruction;
    if (!target.has_feature("simd") || (q.bits() != 64 && q.bits() != 128)) return {};
    PermutationChoice choice{target};
    const unsigned n = q.count(), bits = q.element_bits, first = q.lanes[0] / n;
    const auto matches = [&](auto index) {
        for (unsigned i = 0; i < n; ++i)
            if (q.lanes[i] != index(i)) return false;
        return true;
    };
    const bool single = matches([&](unsigned i) { return first * n + q.lanes[i] % n; });
    if (matches([&](unsigned) { return q.lanes[0]; }))
        choice.offer({{I::VectorDup, first, first, q.lanes[0] % n, bits}});

    // Also try arrangements with wider elements. This recognizes, for
    // example, concatenating the low halves of two four-float vectors.
    for (unsigned g = 1; g * bits <= 64 && g < n; g *= 2) {
        const auto width = g * bits;
        const auto count = n / g;
        for (unsigned h = 0; h < 2; ++h) {
            const auto test = [&](I op, unsigned right, auto index) {
                if (matches([&](unsigned i) {
                        const auto j = index(i / g);
                        return (j < count ? first : right) * n + (j % count) * g + i % g;
                    })) choice.offer({{op, first, right, 0, width}});
            };
            const unsigned alternate = q.lanes[g] / n;
            test(h ? I::VectorZip2 : I::VectorZip1, alternate,
                 [&](unsigned i) { return i % 2 * count + h * (count / 2) + i / 2; });
            test(h ? I::VectorUzp2 : I::VectorUzp1, q.lanes[n / 2] / n,
                 [&](unsigned i) { return 2 * i + h; });
            test(h ? I::VectorTrn2 : I::VectorTrn1, alternate,
                 [&](unsigned i) { return i % 2 * count + (i & ~1U) + h; });
        }
        if (single && width < 64) {
            const auto reverse = (64 / width - 1) * g;
            const PermutationStep rev{I::VectorRev64, first, first, 0, width};
            if (matches([&](unsigned i) { return first * n + (i ^ reverse); }))
                choice.offer({rev});
            if (q.bits() == 128 && matches([&](unsigned i) { return first * n + (i ^ reverse ^ (n / 2)); }))
                choice.offer({rev, {I::VectorExt, 2, 2, 8}});
        }
    }
    const unsigned start = q.lanes[0] % n, last = q.lanes.back() / n;
    if (matches([&](unsigned i) { return (i + start < n ? first : last) * n + (i + start) % n; }))
        choice.offer({{I::VectorExt, first, last, start * bits / 8}});
    if (choice.best && choice.best->issue == 1) return choice.best;

    // A literal mask needs a page address and a quadword load. As for
    // ordinary rows in a transpose, charge half a pair for one load.
    if (q.bits() == 128) {
        const auto price = find_instruction_cost(target.target(), "tbl/q");
        const auto issue = price && target.instruction_cost(*price).issue
            ? target.instruction_cost(*price).issue : 3U;
        const auto lookup = target.instruction_cost(I::VectorTbl).issue;
        const auto pair = find_instruction_cost(target.target(), "ldp/q");
        const auto load = pair ? (target.instruction_cost(*pair).issue + 1) / 2 : 1U;
        const auto extra = 1U + load + (issue > lookup ? issue - lookup : 0U);
        if (single) choice.offer({{I::VectorTbl, first}}, extra);
        else choice.offer({{I::VectorTbl, 0}, {I::VectorTbl, 1}, {I::VectorOrr, 2, 3}}, 2 * extra);
    }
    // Start with either intact input. All lane reads refer to the
    // original register, even when repairing a permutation of one input.
    for (auto base : {first, 1 - first}) {
        if (single && base != first) break;
        std::array<PermutationStep, 16> edits;
        unsigned used = 0;
        for (unsigned i = 0; i < n; ++i) {
            if (q.lanes[i] == base * n + i) continue;
            edits[used] = {I::VectorIns, used ? used + 1 : base, q.lanes[i] / n,
                           i * n + q.lanes[i] % n, bits};
            ++used;
        }
        if (used) choice.offer(std::span(edits).first(used));
    }
    return choice.best;
}

} // namespace cross::aarch64
