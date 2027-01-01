// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 step(u32 x, const u32 *p) {
    u32 n = x + 9;
    switch (*p & 7u32) {
    case 0: return n | 1u32;
    case 1: return n + x;
    case 2: return n * x;
    case 3: return n & x;
    case 4: return n ^ x;
    case 5: return n >> 2;
    case 6: return n * n;
    default: return n / 5u32;
    }
}

// The first XOR feeds a branch and a loop phi. A coalesced copy
// between the XOR and the comparison leaves an anchor with -g.
[[noinline]] global u32 run_cost(const u8 *a, const u8 *b, u32 n) {
    u32 mask = 0, cost = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 left = a[i], right = b[i];
        if (i != 0) {
            if ((mask ^ left) != right) break;
        } else {
            mask = left ^ right;
            if (mask) cost += 5;
        }
        cost += 3;
    }
    return cost;
}

[[noinline]] global i32 centered(const u8 *p, i32 x) { return ((i32)*p - 128) * x; }

[[noinline]] global u32 early_test(const u32 *p, const u32 *q, u32 x, u32 y) {
    u32 n = (*q + 3) * x;
    if (*p & 8u32) return n * 2;
    return n + y;
}

[[noinline]] global f32 dot(const f32 *x, const f32 *y) {
    return x[0]*y[0] + x[1]*y[1] + x[2]*y[2] + x[3]*y[3];
}

[[noinline]] global u32 low_delta(u64 a, u64 b) { return (u32)(a - (b << 7)); }
[[noinline]] global u64 offset(u64 a) { return a + 0x10000u64; }
[[noinline]] global u64 below(u64 a) { return a - 0x10000u64; }

global i32 test() {
    if (low_delta(4u64, 0x100000001u64) != 0xffffff84u32) return 6;
    if (offset(0xffffffffu64) != 0x10000ffffu64 || below(0x100000001u64) != 0xffff0001u64) return 7;
    if (offset(7u64) != 0x10007u64 || below(0x10007u64) != 7u64) return 8;
    f32 x[4] = {1.0f32, 2.0f32, 3.0f32, 4.0f32};
    if (dot(x, x) != 30.0f32) return 5;
    u32 answers[8] = { 13, 17, 52, 4, 9, 3, 169, 2 };
    for (u32 i = 0; i < 8; ++i) {
        if (step(4, &i) != answers[i]) return 1;
    }
    u8 a[3] = {2, 4, 6};
    u8 b[3] = {3, 5, 8};
    if (early_test(answers, answers + 1, 3, 7) != 120 ||
        early_test(answers + 1, answers, 3, 7) != 55) return 4;
    if (centered(a, 100001) != -12600126) return 3;
    if (run_cost(a, b, 3) != 11 || run_cost(a, a, 3) != 9) return 2;
    return 0;
}
