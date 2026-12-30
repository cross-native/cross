// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "middle/mir_permutation.hpp"
#include <bit>

namespace cross::mir::detail {

// The previous vector ends with the first value needed this time.
inline LaneMask previous_lanes(unsigned n) {
    LaneMask mask{};
    for (unsigned i = 0; i < n; ++i) mask[i] = static_cast<std::uint8_t>(n - 1 + i);
    return mask;
}

// Number the input vectors first, then each intermediate in definition
// order. Only the target knows which lane masks are cheap or even legal.
struct Transpose {
    struct Step {
        unsigned a, b;
        LaneMask mask{};
    };
    std::vector<Step> steps{};
    std::array<unsigned, 4> outputs{0, 1, 2, 3};
    unsigned issue{}, instructions{};
    bool structure{};

    bool plan(const Subtarget& target, unsigned bits, bool fp, unsigned n, unsigned fields,
              bool store, std::span<const unsigned> order) {
        if (n < 2 || n > LaneMask{}.size()) return false;
        bool valid = true;
        const auto shuffle = [&](unsigned a, unsigned b, auto lane) {
            Step step{a, b};
            for (unsigned i = 0; i < n; ++i) step.mask[i] = static_cast<std::uint8_t>(lane(i));
            const auto recipe = target.lane_permutation({bits, fp, {step.mask.data(), n}});
            if (!recipe) valid = false;
            else {
                issue += recipe->issue;
                instructions += static_cast<unsigned>(recipe->steps.size());
            }
            const auto result = fields + static_cast<unsigned>(steps.size());
            steps.push_back(step);
            return result;
        };
        if (fields == 1) {
            outputs[0] = shuffle(0, 0, [&](unsigned i) { return n - 1 - i; });
        } else if (order.empty() && fields != 3) {
            // Unzip adjacent rows, then unzip the two halves of each
            // column. Interleaving is the inverse butterfly.
            const auto pair = [&](unsigned a, unsigned b) {
                const auto x = outputs[a], y = outputs[b];
                for (unsigned h : {0U, 1U})
                    outputs[h ? b : a] = shuffle(x, y, [&](unsigned i) {
                        return store ? i % 2 * n + (h * n + i) / 2 : 2 * i + h;
                    });
            };
            if (n == 2 && fields == 4) {
                // Each record spans two registers. Merge corresponding
                // halves directly, with no intermediate shuffles.
                if (store) std::swap(outputs[1], outputs[2]);
                pair(0, 2);
                pair(1, 3);
                if (!store) std::swap(outputs[1], outputs[2]);
            } else {
                if (store && fields == 4) { pair(0, 2); pair(1, 3); }
                for (unsigned i = 0; i < fields; i += 2) pair(i, i + 1);
                if (!store && fields == 4) { pair(0, 2); pair(1, 3); }
            }
        } else if (order.empty() && !store && n == 8 && bits == 32) {
            // Three is coprime to the lane count. Every input lane
            // position therefore supplies exactly one member of each
            // column. Blend in place, then unscramble a single vector.
            for (unsigned k = 0; k < fields; ++k) {
                const auto ab = shuffle(0, 1, [&](unsigned i) {
                    return (i + n) % fields == k ? n + i : i;
                });
                const auto abc = shuffle(ab, 2, [&](unsigned i) {
                    return (i + 2 * n) % fields == k ? n + i : i;
                });
                outputs[k] = shuffle(abc, abc, [&](unsigned i) { return (i * fields + k) % n; });
            }
        } else if (order.empty() && !store && n == 4) {
            // XYZx YZxy Zxyz. Each of the two boundaries contributes
            // two adjacent lanes to each of two output columns.
            const auto part = [&](unsigned a, unsigned b, LaneMask lanes) {
                return shuffle(a, b, [&](unsigned i) { return lanes[i]; });
            };
            const auto ab = part(0, 1, {1, 2, 4, 5});
            const auto bc = part(1, 2, {2, 3, 5, 6});
            outputs[0] = part(0, bc, {0, 3, 4, 6});
            outputs[1] = part(ab, bc, {0, 2, 5, 7});
            outputs[2] = part(ab, 2, {1, 3, 4, 7});
        } else {
            // A row of triples can draw from three registers. Gather
            // the first two in place before filling from the third.
            for (unsigned row = 0; row < fields; ++row) {
                const auto from = [&](unsigned i) {
                    const auto k = row * n + i;
                    if (!order.empty()) return k - k % fields + order[k % fields];
                    return store ? k % fields * n + k / fields : i * fields + row;
                };
                unsigned sources = 0;
                for (unsigned i = 0; i < n; ++i) sources |= 1U << (from(i) / n);
                const unsigned a = static_cast<unsigned>(std::countr_zero(sources));
                sources &= sources - 1;
                const unsigned b = sources ? static_cast<unsigned>(std::countr_zero(sources)) : a;
                sources &= sources - 1;
                auto x = shuffle(a, b, [&](unsigned i) {
                    const auto lane = from(i);
                    return lane % n + (lane / n == a ? 0 : n);
                });
                if (sources) x = shuffle(x, static_cast<unsigned>(std::countr_zero(sources)), [&](unsigned i) {
                    const auto lane = from(i);
                    return sources & (1U << (lane / n)) ? n + lane % n : i;
                });
                outputs[row] = x;
            }
        }
        if (!valid && order.empty() && fields == 3 && std::has_single_bit(n) &&
            ((!store && bits == 8) || (n * bits <= 128 && target.target().cost_model.interleaved_access))) {
            steps.clear();
            outputs = {0, 1, 2, 3};
            issue = instructions = 0;
            valid = true;
            if (store) {
                // Invert the triple deinterleave below, one index bit at
                // a time. The first column is the even lanes of A and B,
                // the last is the odd lanes of B and C. The middle takes
                // even lanes of C followed by odd lanes of A.
                for (unsigned span = 1; span < n; span *= 2) {
                    const auto a = outputs[0], b = outputs[1], c = outputs[2];
                    const auto swapped = shuffle(a, a, [](unsigned i) { return i ^ 1U; });
                    outputs[0] = shuffle(a, b, [](unsigned i) { return 2 * i; });
                    outputs[1] = shuffle(c, swapped, [](unsigned i) { return 2 * i; });
                    outputs[2] = shuffle(b, c, [](unsigned i) { return 2 * i + 1; });
                }
            } else if (n == 32) {
                // Form two independent rows of three half registers.
                // Every following permutation stays in its own half.
                const auto half = n / 2;
                const auto slices = [&](unsigned k) {
                    return shuffle(k / 2, (k + 3) / 2, [&](unsigned i) {
                        return i < half ? k % 2 * half + i : n + (k + 3) % 2 * half + i % half;
                    });
                };
                const auto a = slices(0);
                const auto b = slices(1);
                const auto c = slices(2);
                for (unsigned k = 0; k < fields; ++k) {
                    const auto from = [&](unsigned i) { return i % half * fields + k; };
                    const auto ab = shuffle(a, b, [&](unsigned i) {
                        return i / half * half + from(i) % half + (from(i) < half ? 0 : n);
                    });
                    outputs[k] = shuffle(ab, c, [&](unsigned i) {
                        return from(i) < 2 * half ? i : n + i / half * half + from(i) % half;
                    });
                }
            } else {
                // Interleave the two halves of the whole row. Each
                // pass moves one bit of the record index into place.
                // After log2(n) passes output i reads input 3*i
                // modulo 3*n-1, with the last lane fixed.
                const auto half = n / 2;
                for (unsigned span = 1; span < n; span *= 2) {
                    const auto a = outputs[0], b = outputs[1], c = outputs[2];
                    const auto swap = [&](unsigned x) {
                        return shuffle(x, x, [&](unsigned i) { return i ^ half; });
                    };
                    const auto zip = [&](unsigned x, unsigned y, unsigned start) {
                        return shuffle(x, y, [&](unsigned i) { return i % 2 * n + start + i / 2; });
                    };
                    const auto right = swap(b);
                    const auto last = swap(c);
                    outputs[0] = zip(a, right, 0);
                    outputs[1] = zip(a, last, half);
                    outputs[2] = zip(b, last, 0);
                }
            }
        }
        if (!valid && order.empty() && fields == 2 && store && n >= 4) {
            // Some widths only interleave within each half. Concatenate
            // matching halves of both results to restore memory order.
            steps.clear();
            issue = instructions = 0;
            valid = true;
            const auto half = n / 2;
            const auto unpack = [&](unsigned h) {
                return shuffle(0, 1, [&](unsigned i) {
                    return i % 2 * n + i / half * half + (h * half + i % half) / 2;
                });
            };
            const auto lo = unpack(0), hi = unpack(1);
            for (unsigned h : {0U, 1U})
                outputs[h] = shuffle(lo, hi, [&](unsigned i) { return i / half * n + h * half + i % half; });
        }
        return valid;
    }

    // Retain only the shuffles that feed a used field. Inputs and
    // intermediates share a numbering, so compact in definition order.
    void project(const Subtarget& target, unsigned bits, bool fp, unsigned n,
                 std::span<const std::optional<ValueId>> fields) {
        const auto count = static_cast<unsigned>(fields.size());
        if (std::ranges::all_of(fields, [](auto id) { return id.has_value(); })) return;
        std::vector<bool> live(count + steps.size());
        for (unsigned i = 0; i < count; ++i)
            if (fields[i]) live[outputs[i]] = true;
        for (auto i = steps.size(); i-- > 0;) {
            if (!live[count + i]) continue;
            live[steps[i].a] = live[steps[i].b] = true;
        }
        std::vector<unsigned> index(live.size());
        for (unsigned i = 0; i < count; ++i) index[i] = i;
        unsigned kept = 0;
        issue = instructions = 0;
        for (unsigned i = 0; i < steps.size(); ++i) {
            if (!live[count + i]) continue;
            auto step = steps[i];
            step.a = index[step.a];
            step.b = index[step.b];
            const auto code = target.lane_permutation({bits, fp, {step.mask.data(), n}});
            issue += code->issue;
            instructions += static_cast<unsigned>(code->steps.size());
            index[count + i] = count + kept;
            steps[kept++] = step;
        }
        steps.resize(kept);
        for (unsigned i = 0; i < count; ++i) outputs[i] = index[outputs[i]];
    }

    template<class Emit>
    std::vector<ValueId> emit(const ManagedFunction& f, const Subtarget& target, unsigned bits, bool fp,
                              unsigned n, std::vector<ValueId> values, Emit append) const {
        const auto fields = values.size();
        for (const auto& step : steps) {
            const std::array inputs{values[step.a], values[step.b]};
            // Composing across a structure boundary could discard
            // columns needed to select the single transfer.
            values.push_back(permute_lanes(f, target, {bits, fp, {step.mask.data(), n}}, inputs, append, !structure));
        }
        std::vector<ValueId> result;
        for (unsigned i = 0; i < fields; ++i) result.push_back(values[outputs[i]]);
        return result;
    }
};

} // namespace cross::mir::detail
