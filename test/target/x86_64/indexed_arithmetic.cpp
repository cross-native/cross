// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include <array>
#include <cstdint>

extern "C" uint64_t narrow_shift_left(const uint64_t*, uint64_t*, uintptr_t);
extern "C" uint64_t narrow_shift_right(const uint64_t*, uint64_t*, uintptr_t);
extern "C" uint64_t partial_shift_mask(const uint64_t*, uint64_t*, uintptr_t);
extern "C" uint32_t checked_store_uses(uint32_t*, uint32_t, uint32_t);
extern "C" void checked_packed(double*, double*, uintptr_t, double*);
extern "C" unsigned checked_scalars(uint64_t, uint64_t, uint64_t*);
extern "C" uint64_t checked_blend(const uint64_t*, uint64_t*, uintptr_t, uintptr_t);
extern "C" void checked_trees(const uint32_t*, uint32_t*);
extern "C" void checked_singles(uint64_t, float*);
extern "C" uint64_t checked_gather(const uint64_t*, const uint64_t*, uintptr_t, uintptr_t);
extern "C" void checked_masks(uint64_t, double, double*);
extern "C" double checked_offset(uint64_t, double);
extern "C" double checked_dot(const double*, const double*, uintptr_t, uintptr_t);

extern "C" uint64_t checked_shared_offset(uint64_t, const uint32_t*, const uint32_t*);
extern "C" void checked_scales(const uint64_t*, uint64_t*);
extern "C" void checked_splats(unsigned char*);
extern "C" uint64_t checked_neighbors(const uint64_t*, uint32_t, uint64_t);
extern "C" uint64_t checked_bounds(uint64_t);
extern "C" uint64_t scaled_rotation_steps(uint64_t, uint32_t);

extern "C" uint32_t scaled_dword(uint32_t, uint32_t);
extern "C" uint64_t offset_readers(uint64_t, const uint32_t*);
extern "C" uint32_t shifted_field(uint32_t), partial_field(uint32_t);
extern "C" uint64_t tested_field(uint64_t, uint32_t);

extern "C" void checked_offsets(uint64_t, uint64_t, uint64_t*);
extern "C" uint64_t checked_limit(const uint64_t*, uintptr_t, uintptr_t);

struct Row { int64_t key; uint32_t values[10]; };
extern "C" void add_neighbors(Row*, Row*, uintptr_t);

int main() {
    Row accum{77, {3, 7, 1, 11, 9}}, source{88, {5, 8, 13, 2, 15}};
    add_neighbors(&accum, &source, 2);
    add_neighbors(&accum, &accum, 1);
    if (accum.key != 77 || accum.values[0] != 3 || accum.values[1] != 14 || accum.values[2] != 28 ||
        accum.values[3] != 13 || accum.values[4] != 9) return 1;
    alignas(32) std::array<uint64_t, 8> offsets;
    for (uint64_t base : {UINT64_C(0), UINT64_C(7), UINT64_MAX}) {
        const uint64_t other = ~base;
        checked_offsets(base, other, offsets.data());
        if (offsets != std::array<uint64_t, 8>{base, base + 11, base - 17, base + 0x1984,
                                               base, base + 5, base, other + 13}) return 21;
    }
    constexpr uint64_t lo = UINT64_C(0x2000000000000061), hi = UINT64_C(0xdc00000000000004);
    std::array<uint64_t, 37> samples;
    const uint64_t edges[]{0, lo - 1, lo, lo + 1, hi - 1, hi, hi + 1, UINT64_MAX};
    for (unsigned i = 0; i < samples.size(); ++i) samples[i] = edges[i % 8];
    for (unsigned n = 0; n <= samples.size(); ++n) {
        uint64_t expected = 0;
        for (unsigned r = 0; r < 3; ++r) {
            if (checked_limit(samples.data(), n, r) != expected) return 22;
            for (unsigned i = 0; i < n; ++i) {
                const uint64_t value = samples[i] + r;
                expected += (value < lo ? lo : value > hi ? hi : value) ^ i;
            }
        }
    }
    alignas(16) std::array<uint64_t, 37> shift_input{}, left{}, right{}, partial{};
    for (unsigned i = 0; i < shift_input.size(); ++i) shift_input[i] = ~uint64_t(i) * UINT64_C(0x9e3779b97f4a7c15);
    uint64_t left_sum = narrow_shift_left(shift_input.data(), left.data(), left.size());
    uint64_t right_sum = narrow_shift_right(shift_input.data(), right.data(), right.size());
    uint64_t partial_sum = partial_shift_mask(shift_input.data(), partial.data(), partial.size());
    for (unsigned i = 0; i < shift_input.size(); ++i) {
        const auto x = shift_input[i];
        left_sum -= left[i];
        right_sum -= right[i];
        partial_sum -= partial[i];
        if (left[i] != ((x & UINT64_C(0x1fff1fff1fff1fff)) << 3) ||
            right[i] != ((x & UINT64_C(0xfffffff0fffffff0)) >> 4) ||
            partial[i] != ((x & UINT64_C(0x0fff1fff1fff1fff)) << 3)) return 16;
    }
    if (left_sum || right_sum || partial_sum) return 16;
    const std::array<uint32_t, 4> items{23, 11, 97, 37};
    for (const uint64_t key : {UINT64_C(1), UINT64_C(0xffffffff), UINT64_MAX}) {
        const uint32_t a = uint32_t(key), b = a + 1U;
        if (offset_readers(key, items.data()) != key + a + b + items[a & 3U] + items[b & 3U] ||
            scaled_dword(a, b) != a + 4U * b) return 1;
    }
    for (const uint32_t n : {0U, 0x80000000U, 0xffffffffU, 0x75432100U}) {
        const uint64_t high = UINT64_C(0xdeadbeef00000000);
        const uint32_t field = n >> 12;
        if (shifted_field(n) != field || partial_field(n) != (field & 0x7ffffU) ||
            tested_field(high + n, 37) != high + (field ? field : 37U)) return 1;
    }
    alignas(64) uint32_t lanes[16];
    for (unsigned seed = 0; seed < 32; ++seed) {
        for (unsigned i = 0; i < 16; ++i)
            lanes[i] = (UINT32_C(0x9e3779b9) * (seed + i) ^ (1u << i)) | (1u << seed);
        uint32_t results[18];
        checked_trees(lanes, results);
        unsigned index = 0;
        for (unsigned width : {4u, 8u, 16u}) {
            uint32_t sum = 0, all = UINT32_MAX, any = 0, parity = 0;
            for (unsigned i = 0; i < width; ++i) {
                sum += lanes[i];
                all &= lanes[i];
                any |= lanes[i];
                parity ^= lanes[i];
            }
            const uint32_t last = lanes[width - 1];
            for (uint32_t expected : {sum, all, any, parity, sum - last + lanes[0], parity ^ last ^ (last + 1)})
                if (results[index++] != expected) return 14;
        }
    }
    for (uint32_t low : {UINT32_MAX, 0u, 1u, 5u}) {
        for (uint64_t high : {UINT64_C(0), UINT64_C(0x76543210), UINT64_C(0xffffffff)}) {
            const uint64_t key = (high << 32) | low;
            const uint32_t j = low + 1;
            if (checked_shared_offset(key, lanes, lanes + 7) != (lanes[j] ^ lanes[7 + j]) + uint64_t(j) + key)
                return 16;
        }
    }
    alignas(32) const uint64_t factors[] = {UINT64_MAX, UINT64_C(0x1234567889abcdef), UINT64_C(1) << 32, 0};
    alignas(32) uint64_t products[12];
    checked_scales(factors, products);
    for (unsigned i = 0; i < 4; ++i) {
        if (products[i] != factors[i] * UINT64_C(0xfedbca9876543210) ||
            products[4 + i] != factors[i] * UINT64_C(0x100000007) ||
            products[8 + i] != factors[i] * 29) return 17;
    }
    alignas(64) unsigned char filled[256]{};
    const uint64_t literals[] = {0xf1, 0x89cd, 0x89abcdef, UINT64_C(0x7654fedcba987654)};
    checked_splats(filled);
    for (unsigned group = 0; group < 4; ++group)
        for (unsigned i = 0; i < 64; ++i)
            if (filled[64 * group + i] != uint8_t(literals[group] >> (8 * (i % (1U << group)))))
                return 12;
    const uint64_t neighbors[] = {11, 13, 17, 19, 23, 29, 31, 37};
    uint64_t sum = 0;
    for (unsigned count = 0; count <= 6; ++count) {
        if (checked_neighbors(neighbors, count, UINT64_MAX) != (sum ^ (UINT64_C(10) ^ UINT32_MAX)))
            return 11;
        if (count < 6) sum += neighbors[count + 2];
    }
    uint64_t rotated = UINT64_C(0x0123456789abcdef);
    for (int step = 0; step < 3; ++step) {
        rotated <<= 5;
        rotated = rotated >> 52 | rotated << 12;
    }
    if (scaled_rotation_steps(UINT64_C(0x0123456789abcdef), 5) != rotated) return 18;
    for (uint64_t value : {UINT64_C(0), UINT64_C(0x80000010), UINT64_C(0xffffff00), UINT64_MAX}) {
        const uint64_t masked = value & UINT64_C(0xffffff00);
        if (checked_bounds(value) != (((value & UINT64_C(0x00ffff00)) + 255) * 17 ^ (masked + 256) ^ value)) return 10;
    }
    for (uint32_t a : {3u, 11u}) {
        constexpr uint32_t b = 3;
        std::array<uint32_t, 3> stored{};
        const uint32_t first = a + 3 * b + 7 * 19;
        const uint32_t edge = a == b ? a : a + 3 * b + 7 * 37;
        if (checked_store_uses(stored.data(), a, b) != first + 23 + edge ||
            stored != std::array<uint32_t, 3>{19, 23, 37}) return 9;
    }
    alignas(64) std::array<double, 70> a{}, b{};
    for (unsigned i = 0; i < a.size(); ++i) {
        a[i] = double(int(i % 9) - 4) / 7;
        b[i] = double(int(i % 11) - 5) / 13;
    }
    for (unsigned index = 0; index < 5; ++index) {
        alignas(64) double right[10], result[16];
        for (unsigned i = 0; i < 10; ++i) right[i] = double(i + 3);
        checked_packed(a.data() + 1, right, index, result);
        for (unsigned lane = 0; lane < 4; ++lane) {
            const double left = a[lane + 1], divisor = double(index + lane + 3);
            if (result[lane] != left - divisor || result[lane + 4] != left / divisor ||
                result[lane + 8] != left / divisor + divisor || result[lane + 12] != left - divisor)
                return 6;
        }
        if (right[index] != 2.0) return 7;
    }
    for (unsigned count = 0; count <= 65; ++count) {
        std::array<uint64_t, 65> data{}, indices{};
        for (unsigned i = 0; i < data.size(); ++i) {
            data[i] = (i + 1) * UINT64_C(0x9e3779b97f4a7c15);
            indices[i] = UINT64_MAX - i * 71;
        }
        uint64_t gathered = 0;
        for (unsigned round = 0; round < 3; ++round) {
            for (unsigned i = 0; i < count; ++i) {
                const auto j = indices[i] & (count - 1);
                gathered += (data[j] * 3 ^ data[(j + 17) & (count - 1)]) + round;
            }
        }
        if (checked_gather(data.data(), indices.data(), count, 3) != gathered) return 15;
        double sum = 0;
        for (unsigned i = 0; i < count; ++i) sum += a[i + 1] * b[i + 3];
        if (checked_dot(a.data() + 1, b.data() + 3, count, 2) != sum + sum) return 1;
        // Exact overlap, both overlap directions, and disjoint guarded paths.
        for (unsigned dst : {0u, 1u, 2u, 72u}) {
            std::array<uint64_t, 150> actual{};
            for (unsigned i = 0; i < actual.size(); ++i) actual[i] = i * UINT64_C(11400714819323198485);
            auto expected = actual;
            uint64_t hash = 0;
            for (unsigned round = 0; round < 2; ++round) {
                for (unsigned i = 0; i < count; ++i) {
                    const auto x = expected[i + 1];
                    auto mixed = ((x & UINT64_C(0x00ff00ff00ff00ff)) << 8) |
                                 ((x & UINT64_C(0xff00ff00ff00ff00)) >> 8);
                    mixed += round * UINT64_C(7046029254386353131);
                    expected[dst + i] = mixed;
                    hash ^= mixed + i;
                }
            }
            if (checked_blend(actual.data()+1, actual.data()+dst, count, 2) != hash || actual != expected)
                return 2;
        }
        std::array<uint64_t, 8> words{};
        words.fill(UINT64_MAX);
        const uint64_t x = UINT64_MAX - count;
        if (checked_offset(x, 1.25) != ((x & 4) ? 0.75 : 2.0)) return 5;
        constexpr unsigned masks[] = {1, 2, 4, 8, 16, 3};
        float singles[6];
        checked_singles(x, singles);
        double selected[6];
        checked_masks(x, 1.25, selected);
        for (unsigned i = 0; i < 6; ++i) {
            const bool test_zero = masks[i] == 2 || masks[i] == 8 || masks[i] == 3;
            const bool take_first = ((x & masks[i]) == 0) == test_zero;
            if (singles[i] != (take_first ? 0.75f : -0.5f)) return 13;
            if (selected[i] != (take_first ? 2.0 : 0.75)) return 8;
        }
        if (checked_scalars(x, uint64_t(count) << 32, words.data())) return 3;
        if (words[0] != UINT64_MAX - 14 || words[1] != UINT64_C(0x1234567887654321) ||
            words[3] != UINT64_C(0xffffffff00000000) || words[4] != UINT64_MAX - 2 ||
            words[6] != UINT64_MAX - 18) return 4;
    }
}
