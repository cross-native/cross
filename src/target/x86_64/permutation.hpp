// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "target/permutation.hpp"
#include "target/x86_64/features.hpp"
#include "target/x86_64/instructions.hpp"

namespace cross::x86_64 {

// Extract one subword of each lane, then join two vectors. For
// bytes, masking the low byte takes one instruction less than
// sign extension. AVX2 packs within each 128-bit half.
inline void subword_pack(PermutationChoice& choice, bool wide, bool vex, unsigned bits,
                         bool high, unsigned first, unsigned last) {
    using I = Instruction;
    const bool bytes = bits == 8;
    const auto pack = bytes ? (vex ? I::Vpackuswb : I::Packuswb) : (vex ? I::Vpackssdw : I::Packssdw);
    std::array<PermutationStep, 6> steps;
    unsigned used = 0;
    const auto extract = [&](unsigned source) {
        if (!bytes && !high) {
            steps[used] = {vex ? I::Vpslld : I::Pslld, source, source, bits};
            source = 2 + used++;
        }
        const auto op = !bytes ? (vex ? I::Vpsrad : I::Psrad) :
                        high ? (vex ? I::Vpsrlw : I::Psrlw) : (vex ? I::Vpand : I::Pand);
        steps[used] = {op, source, source, bits};
        return 2 + used++;
    };
    const auto a = extract(first), b = extract(last);
    steps[used++] = {pack, a, b};
    if (wide) {
        const auto packed = used + 1;
        steps[used++] = {I::Vpermq, packed, packed, 0xd8};
    }
    choice.offer(std::span(steps).first(used), bytes && !high);
}

// A dword shuffle can also move whole groups of smaller elements or the
// two words of a double. Do not split a group unless they move together.
inline std::optional<PermutationRecipe> price_permutation(
    const Subtarget& target, const LanePermutation& q, bool resident_index) {
    using I = Instruction;
    const bool vex = target.has_feature(Feature::Avx), avx2 = target.has_feature(Feature::Avx2);
    const bool wide = q.bits() == 256;
    if (q.bits() != 128 && !(wide && vex) &&
        !(q.bits() == 512 && target.has_feature(Feature::Avx512f))) return {};
    const unsigned n = q.count(), bytes = q.element_bits / 8, first = q.lanes[0] / n;
    PermutationChoice choice{target};
    const auto matches = [&](auto index) {
        for (unsigned i = 0; i < n; ++i)
            if (q.lanes[i] != index(i)) return false;
        return true;
    };
    const auto last = q.lanes.back() / n;
    const bool single = std::ranges::all_of(q.lanes, [&](unsigned lane) { return lane / n == first; });
    if (q.bits() == 512) {
        if (!single || (bytes != 4 && bytes != 8)) return {};
        // VSHUFI32X4 chooses one source quarter for each output
        // quarter. VPERMILPS can repeat a dword order inside them.
        const auto dword = [&](unsigned i) {
            const auto words = bytes / 4;
            return (q.lanes[i / words] % n) * words + i % words;
        };
        unsigned quarters = 0, order = 0;
        bool regular = true;
        for (unsigned i = 0; i < 4; ++i) {
            quarters |= (dword(4 * i) / 4) << (2 * i);
            order |= (dword(i) % 4) << (2 * i);
            for (unsigned j = 0; j < 4; ++j)
                regular &= dword(4 * i + j) / 4 == dword(4 * i) / 4 &&
                           dword(4 * i + j) % 4 == dword(j) % 4;
        }
        if (regular) {
            const PermutationStep groups{I::Vshufi32x4, first, first, quarters};
            if (order == 0xe4) choice.offer({groups});
            else if (quarters == 0xe4) choice.offer({{I::Vpermilps, first, first, order}});
            else choice.offer({groups, {I::Vpermilps, 2, 2, order}});
        }
        choice.offer({{I::Vpermd, first}}, !resident_index);
        return choice.best;
    }
    const unsigned half = 16 / bytes;
    if (!wide || bytes >= 4 || avx2) {
        const auto other = q.lanes[1] / n;
        for (unsigned high = 0; high < 2; ++high) {
            if (!matches([&](unsigned i) {
                    return (i % 2 ? other : first) * n + (i / half) * half + high * half / 2 + i % half / 2;
                })) continue;
            const auto op = bytes == 1
                ? (vex ? (high ? I::Vpunpckhbw : I::Vpunpcklbw) : (high ? I::Punpckhbw : I::Punpcklbw))
                : bytes == 2
                ? (vex ? (high ? I::Vpunpckhwd : I::Vpunpcklwd) : (high ? I::Punpckhwd : I::Punpcklwd))
                : bytes == 4
                ? (vex ? (high ? I::Vunpckhps : I::Vunpcklps) : (high ? I::Unpckhps : I::Unpcklps))
                : (vex ? (high ? I::Vunpckhpd : I::Vunpcklpd) : (high ? I::Unpckhpd : I::Unpcklpd));
            choice.offer({{op, first, other}});
        }
    }
    const auto byte = [&](unsigned i) { return q.lanes[i / bytes] * bytes + i % bytes; };
    const unsigned words = q.bits() / 32;
    std::array<unsigned, 8> d{};
    bool aligned = true, local = true, repeat = true;
    for (unsigned i = 0; i < words; ++i) {
        d[i] = byte(i * 4) / 4;
        for (unsigned j = 0; j < 4; ++j) aligned &= byte(i * 4 + j) == 4 * d[i] + j;
        local &= d[i] % words / 4 == i / 4;
        repeat &= d[i] % 4 == d[i % 4] % 4 && d[i] / words == d[i % 4] / words;
    }
    const auto shuffle = vex ? I::Vshufps : I::Shufps;
    const auto permute = vex ? I::Vpermilps : I::Pshufd;
    const auto control = [](unsigned a, unsigned b, unsigned c, unsigned d) {
        return a % 4 + 4 * (b % 4) + 16 * (c % 4) + 64 * (d % 4);
    };
    if (aligned) {
        const auto imm = control(d[0], d[1], d[2], d[3]);
        const unsigned lo = d[0] / words, hi = d[2] / words;
        if (local && repeat) {
            if (!wide && !single && (imm == 0x44 || imm == 0xee) && lo == d[1] / words && hi == d[3] / words) {
                if (imm == 0x44) choice.offer({{vex ? I::Vmovlhps : I::Movlhps, lo, hi}});
                else choice.offer({{vex ? I::Vmovhlps : I::Movhlps, hi, lo}});
            }
            if (single) choice.offer({{permute, first, first, imm}});
            else if (lo == d[1] / words && hi == d[3] / words)
                choice.offer({{shuffle, lo, hi, imm}});
        }
        if (!wide && !vex && matches([&](unsigned i) { return (i ? last : first) * n + i; }) &&
            q.element_bits == 32)
            choice.offer({{I::Movss, last, first}});
        if (target.has_feature(Feature::Sse41)) {
            unsigned blend = 0;
            bool in_place = true;
            for (unsigned i = 0; i < words; ++i) {
                in_place &= d[i] % words == i;
                blend |= (d[i] / words) << i;
            }
            if (in_place) choice.offer({{vex ? I::Vblendps : I::Blendps, 0, 1, blend}});
            if (!wide) for (unsigned base : {0U, 1U}) {
                unsigned changed = 0, at = 0;
                for (unsigned i = 0; i < words; ++i)
                    if (d[i] != base * words + i) { ++changed; at = i; }
                if (changed == 1)
                    choice.offer({{vex ? I::Vinsertps : I::Insertps, base, d[at] / 4, (d[at] % 4) * 64 + at * 16}});
            }
        }
        if (wide) {
            bool groups = true;
            for (unsigned i = 0; i < 8; ++i)
                groups &= d[i] / 4 == d[i / 4 * 4] / 4 && d[i] % 4 == d[i % 4] % 4;
            if (!single && avx2) {
                // Pick one pair of dwords from each source in each
                // half, then put those pairs in the requested order.
                // In particular this unzips a column of eight records.
                std::array<unsigned, 4> picks{}, order{};
                unsigned seen = 0;
                bool possible = true;
                for (unsigned i = 0; i < 4; ++i) {
                    const auto a = d[2 * i], b = d[2 * i + 1], src = a / 8;
                    const auto pair = a % 4 + 4 * (b % 4);
                    if (a / 4 != b / 4 || ((seen >> src) & 1U && picks[src] != pair)) possible = false;
                    picks[src] = pair;
                    seen |= 1U << src;
                    order[i] = (a / 4 % 2) * 2 + src;
                }
                if (possible)
                    choice.offer({{I::Vshufps, 0, 1, picks[0] + 16 * picks[1]},
                                  {I::Vpermq, 2, 2, control(order[0], order[1], order[2], order[3])}});
            }
            if (groups) {
                const PermutationStep halves{I::Vperm2f128, 0, 1, d[0] / 4 + 16 * (d[4] / 4)};
                if (imm == 0xe4) choice.offer({halves});
                else choice.offer({halves, {permute, 2, 2, imm}});
            }
            if (single && avx2) {
                // One variable permutation with a literal dword index vector.
                choice.offer({{I::Vpermd, first}}, !resident_index);
                bool pairs = true;
                for (unsigned i = 0; i < 8; i += 2) pairs &= d[i] % 2 == 0 && d[i + 1] == d[i] + 1;
                if (pairs) choice.offer({{I::Vpermq, first, first,
                                          control(d[0] / 2, d[2] / 2, d[4] / 2, d[6] / 2)}});
            }
        } else if (!single && (!choice.best || choice.best->issue > 1)) {
            // With two words from each source a first shuffle groups them
            // by input. With three from one, form the mixed half first.
            unsigned zeros = 0;
            for (unsigned i = 0; i < 4; ++i) zeros += d[i] < 4;
            if (zeros == 2) {
                unsigned a = 0, b = 2, gather = 0, order = 0;
                for (unsigned i = 0; i < 4; ++i) {
                    const auto slot = d[i] < 4 ? a++ : b++;
                    gather |= (d[i] % 4) << (slot * 2);
                    order |= slot << (i * 2);
                }
                choice.offer({{shuffle, 0, 1, gather}, {permute, 2, 2, order}});
            } else {
                const unsigned i = lo == d[1] / 4 ? 2 : 0;
                const auto mixed = control(d[i], d[i], d[i + 1], d[i + 1]);
                choice.offer({{shuffle, d[i] / 4, d[i + 1] / 4, mixed},
                              {shuffle, i ? lo : 2, i ? 2 : hi,
                               i ? control(d[0], d[1], 0, 2) : control(0, 2, d[2], d[3])}});
            }
        }
    }
    const auto start = q.lanes[0] % half;
    if ((!wide || avx2) && target.has_feature(Feature::Ssse3) &&
        matches([&](unsigned i) {
            return (i % half + start < half ? first : last) * n +
                   (i / half) * half + (i % half + start) % half;
        })) choice.offer({{vex ? I::Vpalignr : I::Palignr, last, first, start * bytes}});

    if (!wide && !vex && bytes == 1 && single && !target.has_feature(Feature::Ssse3)) {
        // Reverse words and then swap adjacent bytes. The other common
        // byte order exchanges the low bytes of adjacent words only.
        if (matches([&](unsigned i) { return first * n + n - 1 - i; }))
            choice.offer({{I::Pshufd, first, first, 0x1b}, {I::Pshuflw, 2, 2, 0xb1}, {I::Pshufhw, 3, 3, 0xb1},
                          {I::Psllw, 4, 4, 8}, {I::Psrlw, 4, 4, 8}, {I::Por, 5, 6}});
        if (matches([&](unsigned i) { return first * n + (i % 2 ? i : i ^ 2); }))
            choice.offer({{I::Pshuflw, first, first, 0xb1}, {I::Pshufhw, 2, 2, 0xb1},
                          {I::Psllw, 3, 3, 8}, {I::Psrlw, 4, 4, 8},
                          {I::Psrlw, first, first, 8}, {I::Psllw, 6, 6, 8}, {I::Por, 5, 7}});
    }
    if ((!wide || avx2) && bytes <= 2 && !single) {
        const unsigned odd = q.lanes[0] % 2;
        if (matches([&](unsigned i) { return (i < n / 2 ? first : last) * n + (2 * i + odd) % n; })) {
            if (wide && bytes == 1) {
                // A repeated even/odd table compacts both sources.
                // Blend their qwords before exchanging the middle two.
                choice.offer({{I::Vpshufb, first, 0, odd, 8}, {I::Vpshufb, last, 0, odd, 8},
                              {I::Vblendps, 2, 3, 0xcc}, {I::Vpermq, 4, 4, 0xd8}}, 1);
            } else subword_pack(choice, wide, vex, bytes * 8, odd, first, last);
        }
    }
    if (wide && avx2 && !single && bytes == 1 &&
        matches([&](unsigned i) { return q.lanes[i] / n * n + i / half * half + q.lanes[i] % half; }))
        choice.offer({{I::Vpshufb, 0}, {I::Vpshufb, 1}, {I::Por, 2, 3}}, 2);
    if (wide && avx2 && single) {
        const auto flip = (q.lanes.front() % n) / half;
        if (matches([&](unsigned i) {
                return first * n + (i / half ^ flip) * half + q.lanes[i] % half;
            })) {
            // The literal is applied before exchanging the two halves.
            if (!flip) choice.offer({{I::Vpshufb, first}}, 1);
            else if (matches([&](unsigned i) {
                         return first * n + (i / half ^ 1) * half + q.lanes[i % half] % half;
                     })) choice.offer({{I::Vpshufb, first}, {I::Vpermq, 2, 2, 0x4e}}, 1);
        }
    }
    if (!wide && target.has_feature(Feature::Ssse3)) {
        if (single) choice.offer({{I::Pshufb, first}}, 1);
        else choice.offer({{I::Pshufb, 0}, {I::Pshufb, 1}, {I::Por, 2, 3}}, 2);
    }
    return choice.best;
}

inline std::optional<PermutationRecipe> lane_permutation(const Subtarget& target, const LanePermutation& q) {
    return price_permutation(target, q, false);
}

} // namespace cross::x86_64
