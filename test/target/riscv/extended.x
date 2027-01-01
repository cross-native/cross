// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 quotient(u32 x, u32 y, u32 z) {
    return ((x + y) * z) / y;
}

[[noinline]] global bool below(u32 x, u32 y) { return x < y; }
[[noinline]] global i64 signed_sum(i32 x, i32 y) { return x + y; }
[[noinline]] global u64 widened(u32 x) { return x; }
[[noinline]] global u32 at(in const u32 *p, u32 i) { return p[i]; }
[[noinline]] global u32 low(u64 x) { return (u32)x; }

global volatile u32 high = 0x80000001u32;
global volatile u64 full = 0x1234567880000001u64;

global i32 test_main() {
    u32 x = high;
    if (below(x, 0x7fffffffu32) || !below(0, x)) return 1;
    if (quotient(x, 2, 3) != 0x40000004u32) return 2;
    if (signed_sum((i32)x, 1) != -2147483646i64) return 3;
    if (widened(x) != 2147483649u64) return 4;
    if (low(full) != x || (x >> 1) != 0x40000000) return 5;
    u32 a[2] = {0, x};
    if (at(a, 1) != x) return 6;
    return (x ^ 0x80000000u32) != 1;
}
