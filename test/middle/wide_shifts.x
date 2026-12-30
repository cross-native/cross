// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 first_word(u64 x, u32 n) {
    $::assume(n < 32);
    return x >> n;
}

[[noinline]] global i64 second_word(i64 x, u32 n) {
    $::assume(n >= 32);
    $::assume(n < 64);
    return x >> n;
}

[[noinline]] global u64 masked_word(u64 x, u32 n) { return x << ((n & 31) | 32); }
[[noinline]] global u64 checked_word(u64 x, u32 n) {
    if (n >= 32) return 0;
    return x << n;
}

[[noinline]] global u64 swapped_scale(u64 x) {
    return ($::bswap(x) << 24) * 0x123456789abcdef1u64;
}

[[noinline]] global u32 field(u64 x, u32 bits) {
    return (u32)(((x << 8) * 0x123456789abcdef1u64) >> (64 - bits));
}

[[noinline]] global u32 merge(u64 x, u32 bits, u32 *p) {
    *p = (u32)x;
    u32 value = (u32)(x >> (64 - bits));
    *p += value;
    return value == 0 ? 1 : value;
}

[[noinline]] global u32 equal_fields(u64 x, u64 y, u32 a, u32 b, u32 *dst) {
    if ((x >> 1) == (y >> 1) && a == b) *dst = a;
    return *dst;
}

[[noinline]] global u32 different_fields(u64 x, u64 y, u32 a, u32 b, u32 *dst) {
    if ((x >> 1) != (y >> 1) || a != b) *dst = a;
    return *dst;
}

global i32 test_entry() {
    const u64 x = 0xfedcba9876543210u64;
    const u64 product = x * 0x3456789abcdef100u64;
    if (swapped_scale(x) != 0x52ea164f1e000000u64) return 8;
    u32 sum = 0;
    for (u32 i = 0; i < 64; i++) {
        if (first_word(x, i & 31) != (x >> (i & 31))) return 1;
        if (second_word((i64)x, i | 32) != ((i64)x >> (i | 32))) return 2;
        if (masked_word(x, i) != (x << (i | 32))) return 3;
        if (checked_word(x, i) != (i < 32 ? x << i : 0)) return 4;
        if (field(x, 64 - i) != (u32)(product >> i)) return 5;
        const u32 word = (u32)(x >> i);
        if (merge(x, 64 - i, &sum) != (word ? word : 1)) return 6;
        if (sum != (u32)x + word) return 7;
    }
    for (u32 i = 0; i < 8; i++) {
        u64 y = x ^ 1;
        if (i & 1) y ^= 2;
        if (i & 2) y ^= 1u64 << 48;
        const u32 b = (i & 4) ? 2 : 3;
        sum = 0;
        if (equal_fields(x, y, 3, b, &sum) != (i ? 0 : 3)) return 9;
        sum = 0;
        if (different_fields(x, y, 3, b, &sum) != (i ? 3 : 0)) return 10;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
