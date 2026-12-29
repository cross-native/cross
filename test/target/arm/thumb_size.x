// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u8 table[19000];

[[noinline]] global u32 fields(u8 *p) {
    return p[18372] + p[18375];
}

[[noinline]] global i32 less(i64 a, i64 b) { return a < b; }
[[noinline]] global i32 greater(i64 a, i64 b) { return a > b; }
[[noinline]] global i32 below(i64 a, i64 b) { return a <= b; }
[[noinline]] global i32 above(i64 a, i64 b) { return a >= b; }

[[noinline]] global i32 bit(u32 x) {
    if (x & 4096) return less(x, 8192);
    return 0;
}

[[noinline]] global f32 adjust(f32 x) {
    return x*1.5f32 + 0.3125f32;
}

[[noinline]] global f32 sum(f32 a, f32 b, f32 c) { return c + a*b; }
[[noinline]] global f32 difference(f32 a, f32 b, f32 c) { return c - a*b; }

[[noinline]] global u32 pair(u32 a, u32 b, u32 *dst) {
    dst[100] = b;
    dst[101] = a;
    return a;
}

global i32 test_main() {
    i64 hi = 0x7fffffffffffffffi64, lo = -hi - 1;
    if (!less(lo, hi) || !greater(hi, lo) || !below(lo, hi) || !above(hi, lo)) return 1;
    if (less(hi, lo) || greater(lo, hi) || below(hi, lo) || above(lo, hi)) return 2;
    if (!less(-2, -1) || !above(-1, -2) || greater(-2, -1) || below(-1, -2)) return 3;
    if (less(4, 4) || !below(4, 4) || !above(4, 4) || greater(4, 4)) return 4;
    if (!less(0xffffffffi64, 0x100000000i64)) return 5;
    if (bit(1) || !bit(4097) || bit(8192)) return 6;
    table[18372] = 3;
    table[18375] = 4;
    if (fields(table) != 7) return 7;
    if (adjust(0.25f32) != 0.6875f32) return 8;
    u32 words[102];
    if (pair(4, 7, words) != 4 || words[100] != 7 || words[101] != 4) return 9;
    // The product rounds to one. A single rounding gives a nonzero residual.
    f32 a = 0x1.000002p0f32, b = 0x1.fffffcp-1f32;
    if (sum(a, b, -1.0f32) != 0 || difference(a, b, 1.0f32) != 0) return 10;
    return 0;
}
