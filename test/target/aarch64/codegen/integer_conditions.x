// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global u32 bounded_mask(in u32 x, in u32 mask, in u32 limit) {
    return (x < limit && (mask & 48u32) != 0u32) ? 22u32 : 10u32;
}

[[noinline, runtime_only]] global u32 either_mask(in u32 x, in u32 mask, in u32 limit) {
    return (x > limit || (mask & 48u32) == 0u32) ? 19u32 : 11u32;
}

[[noinline, runtime_only]] global u64 distance_cost(in u64 low, in u64 high, in u64 divisor) {
    if (low < high) return (high - low) / divisor;
    return low ^ high;
}

[[noinline, runtime_only]] global u64 mixed_view(in u64 x, in u32 n) {
    u32 hash = (u32)x ^ n;
    return x + (u64)(hash & 3u32);
}

[[abi("aapcs64"), noinline, runtime_only]]
global u32 combine_words(in u32 a, in u32 b) {
    return (a << 5u32) ^ b;
}

[[abi("aapcs64"), noinline, runtime_only]]
global u32 mask_at_call(in u64 x, in u32 salt) {
    u32 result = combine_words((u32)x & 15u32, salt);
    return (u32)(x >> 32) + result;
}

[[abi("aapcs64"), noinline, runtime_only]]
global u32 live_after_mask(in u64 x, in u32 salt) {
    u32 result = combine_words((u32)x & 15u32, salt);
    return (u32)x + result;
}

[[noinline, runtime_only]] global u32 adjust(in u8 *p, in u32 c, in u32 limit) {
    u8 prior = *p;
    u32 n = c < limit ? 4u32 : (u32)prior;
    if (c == 7u32) n = 17u32;
    if (n != (u32)prior) *p = (u8)n;
    return (u32)*p * limit;
}

[[noinline, runtime_only]] global u64 plus(in u64 a, in u64 b) { return (a << 2) + b; }

[[noinline, runtime_only]] global u64 picked(in u64 left, in u64 right, in u64 limit) {
    u64 k = 0;
    while (k != limit) {
        if (left == right) left = right;
        else left = plus(left, right);
        right = (right >> 1) + k;
        ++k;
    }
    return left - right;
}

[[noinline, runtime_only]] global u64 remainder(in u64 value, in u64 step) {
    while (value >= step) value = value - step;
    return value;
}

[[noinline, runtime_only]] global u64 accumulate(in u64 a, in u64 b, in u32 n) {
    for (u32 i = 0; i < n; ++i) {
        if ((u32)a == (u32)b) a = b;
        else a = a * 3u64 + b;
        b += i;
    }
    return a;
}

// The counter reaching the join after the nested stores has a single
// incoming value. The loop header and increment have distinct inputs.
[[noinline, runtime_only]] global u32 count_changes(in u32 *p, in u32 n) {
    u32 count = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        u32 prior = p[i];
        if (prior == 0u32) {
            if (p[2] == 0u32) p[1] = p[1] > 15u32 ? p[1] - 15u32 : 7u32;
            p[3] = 0u32;
        }
        if (prior != p[i]) ++count;
    }
    return count;
}

[[noinline, runtime_only]] global i32 outside_sign(in i32 x) {
    i32 mask = 0 - (i32)(x >= 0);
    return (u32)x > 81u32 ? mask : x;
}

[[noinline, runtime_only]] global i32 shared_sign(in i32 x) {
    i32 mask = 0 - (i32)(x >= 0);
    i32 selected = (u32)x > 81u32 ? mask : x;
    return selected ^ mask;
}

[[noinline, runtime_only]] global u32 all_zero(in const i16 *p) {
    if (p[0] == 0 && p[1] == 0 && p[2] == 0) return 3;
    return 0;
}

global u32 test_main() {
    if (bounded_mask(1u32, 16u32, 2u32) != 22u32) return 1u32;
    if (bounded_mask(2u32, 16u32, 2u32) != 10u32) return 2u32;
    if (bounded_mask(1u32, 8u32, 2u32) != 10u32) return 3u32;
    if (either_mask(2u32, 16u32, 2u32) != 11u32) return 4u32;
    if (either_mask(3u32, 16u32, 2u32) != 19u32) return 5u32;
    if (either_mask(2u32, 8u32, 2u32) != 19u32) return 6u32;
    if (distance_cost(4u64, 39u64, 7u64) != 5u64) return 7u32;
    if (distance_cost(0xffffffffffffffffu64, 0u64, 1u64) != 0xffffffffffffffffu64) return 8u32;
    if (distance_cost(5u64, 5u64, 2u64) != 0u64) return 9u32;
    if (mixed_view(0x7000000013u64, 2u32) != 0x7000000014u64) return 10u32;
    u8 value = 241u8;
    if (adjust(&value, 20u32, 9u32) != 2169u32 || value != 241u8) return 11u32;
    if (adjust(&value, 2u32, 9u32) != 36u32 || value != 4u8) return 12u32;
    if (adjust(&value, 7u32, 9u32) != 153u32 || value != 17u8) return 13u32;
    if (picked(5u64, 5u64, 1u64) != 3u64) return 14u32;
    if (picked(8u64, 3u64, 2u64) != 140u64) return 15u32;
    if (remainder(3u64, 7u64) != 3u64) return 16u32;
    if (remainder(29u64, 7u64) != 1u64) return 17u32;
    if (accumulate(9u64, 0x100000009u64, 1u32) != 0x100000009u64) return 18u32;
    u32 cells[4] = {1u32, 0u32, 0u32, 9u32};
    if (count_changes(cells, 4u32) != 1u32 || cells[1] != 7u32 || cells[3] != 0u32) return 19u32;
    cells[0] = 0u32;
    cells[1] = 40u32;
    if (count_changes(cells, 3u32) != 0u32 || cells[1] != 10u32) return 20u32;
    if (mask_at_call(0xdeadbeef800000a3u64, 21u32) != 0xdeadbf64u32) return 21u32;
    if (live_after_mask(0xdeadbeef800000a3u64, 21u32) != 0x80000118u32) return 22u32;
    if (outside_sign((i32)0x80000000u32) != 0 || outside_sign(-1) != 0 ||
        outside_sign(0) != 0 || outside_sign(81) != 81 || outside_sign(82) != -1 ||
        outside_sign(0x7fffffff) != -1) return 23u32;
    if (shared_sign(12) != ~12 || shared_sign(-22) != 0 || shared_sign(101) != 0) return 24u32;
    i16 items[3] = {0, 0, 0};
    if (!all_zero(items)) return 25u32;
    items[1] = -256;
    if (all_zero(items)) return 26u32;
    return 0u32;
}
