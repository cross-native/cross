// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u8 byte_range(i32 x) {
    if ((u32)x > 255u32) {
        if (x < 0) x = 0;
        else x = 255;
    }
    return (u8)x;
}

[[noinline]] global u16 word_range(i64 x) {
    if ((u64)x >= 65536u64) {
        if (x >= 0) x = 65535;
        else x = 0;
    }
    return (u16)x;
}

[[noinline]] global u8 low_first(i64 x) {
    if (x < 0) x = 0;
    else if (x > 255) x = 255;
    return (u8)x;
}

[[noinline]] global u16 high_first(i32 x) {
    if (x >= 65536) x = 65535;
    else if (x < 0) x = 0;
    return (u16)x;
}

[[noinline]] global i32 shared(i32 x, u8 *dest) {
    if ((u32)x > 255u32) x = x < 0 ? 0 : 255;
    *dest = (u8)x;
    return x;
}

[[noinline]] global u8 different_limit(i32 x) {
    if ((u32)x > 254u32) x = x < 0 ? 0 : 254;
    return (u8)x;
}

[[noinline]] global i32 live(i32 x) { return (x * -72001) ^ x; }
[[noinline]] global i32 dead(i32 x) { return x * 361; }

[[noinline]] global i32 sums(i32 x, i32 a, i32 b) {
    i32 bias = x + 257;
    return ((bias + a) >> 3) ^ ((b + bias) >> 2);
}

// An empty block in one arm disappears after the first if-conversion.
[[noinline]] global i32 order_pairs(i32 *a, i32 *b, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) {
        i32 x = a[i], y = b[i];
        i32 lo, hi;
        if (x < y) {
            lo = x;
            hi = y;
        } else {
            hi = x;
            goto lower;
        lower:
            lo = y;
        }
        sum = (sum * 5 + hi) ^ lo;
    }
    return sum;
}

global i32 test_main() {
    i64 inputs[13] = {
        (i64)0x8000000000000000u64, -2147483648i64, -1, 0, 1, 254, 255,
        256, 65534, 65535, 65536, 2147483647, 0x7fffffffffffffffi64
    };
    u8 bytes[13] = {0, 0, 0, 0, 1, 254, 255, 255, 255, 255, 255, 255, 255};
    u16 words[13] = {0, 0, 0, 0, 1, 254, 255, 256, 65534, 65535, 65535, 65535, 65535};
    for (i32 i = 0; i < 13; ++i) {
        i64 x = inputs[i];
        if (low_first(x) != bytes[i] || word_range(x) != words[i]) return 1;
        if (i == 0 || i == 12) continue;
        i32 y = (i32)x;
        if (byte_range(y) != bytes[i] || high_first(y) != words[i]) return 2;
        u8 dest;
        if (shared(y, &dest) != bytes[i] || dest != bytes[i]) return 3;
        if (different_limit(y) != (bytes[i] == 255 ? 254 : bytes[i])) return 4;
        u32 bits = (u32)y;
        if ((u32)live(y) != ((bits * 4294895295u32) ^ bits)) return 5;
        if ((u32)dead(y) != bits * 361u32) return 6;
    }
    if (sums(2147483647, -1025, -255) != ((2147482879 >> 3) ^ (-2147483647 >> 2))) return 7;
    if (sums(0, -258, 2147483647) != (-1 ^ (-2147483392 >> 2))) return 8;
    i32 a[3] = {2, 5, 1};
    i32 b[3] = {7, 3, 1};
    if (order_pairs(a, b, 0) != 0 || order_pairs(a, b, 3) != 147) return 9;
    return 0;
}

global i32 test_entry() { return test_main(); }
