// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The frame reaches past 32 KB, so an access to most of its slots forms the
// address in $at. The loop's edge moves more values between slots than there
// are registers, in one cycle: none of them may wait in $at.
static volatile u32 sink;

// A callee whose ABI aligns the stack further makes the caller realign its
// frame. Such a frame has no layout yet when the edges are written.
#ifdef REALIGNED
[[abi("x32"), noinline]] global u32 low(u32 b) { return b & 255; }
#else
static u32 low(u32 b) { return b & 255; }
#endif

static u32 start(u32 i, u32 a, u32 b) { return a * (i * 5 + 3) + (b ^ i * 9); }

[[abi("o32"), noinline]] global u32 rotate(u32 a, u32 b, u32 n) {
    volatile u8 bytes[32768];
    bytes[a & 255] = (u8)low(b);
    u32 x0 = start(0, a, b); u32 x1 = start(1, a, b); u32 x2 = start(2, a, b);
    u32 x3 = start(3, a, b); u32 x4 = start(4, a, b); u32 x5 = start(5, a, b);
    u32 x6 = start(6, a, b); u32 x7 = start(7, a, b); u32 x8 = start(8, a, b);
    u32 x9 = start(9, a, b); u32 x10 = start(10, a, b); u32 x11 = start(11, a, b);
    u32 x12 = start(12, a, b); u32 x13 = start(13, a, b); u32 x14 = start(14, a, b);
    u32 x15 = start(15, a, b); u32 x16 = start(16, a, b); u32 x17 = start(17, a, b);
    u32 x18 = start(18, a, b); u32 x19 = start(19, a, b); u32 x20 = start(20, a, b);
    u32 x21 = start(21, a, b); u32 x22 = start(22, a, b); u32 x23 = start(23, a, b);
    u32 x24 = start(24, a, b); u32 x25 = start(25, a, b); u32 x26 = start(26, a, b);
    u32 x27 = start(27, a, b);
    for (u32 i = 0; i < n; ++i) {
        u32 first = x0;
        x0 = x1; x1 = x2; x2 = x3; x3 = x4; x4 = x5; x5 = x6; x6 = x7; x7 = x8; x8 = x9; x9 = x10;
        x10 = x11; x11 = x12; x12 = x13; x13 = x14; x14 = x15; x15 = x16; x16 = x17; x17 = x18;
        x18 = x19; x19 = x20; x20 = x21; x21 = x22; x22 = x23; x23 = x24; x24 = x25; x25 = x26;
        x26 = x27; x27 = first;
        sink += x2;
    }
    return bytes[a & 255] + x0 * 1 + x1 * 2 + x2 * 3 + x3 * 4 + x4 * 5 + x5 * 6 + x6 * 7 + x7 * 8 +
           x8 * 9 + x9 * 10 + x10 * 11 + x11 * 12 + x12 * 13 + x13 * 14 + x14 * 15 + x15 * 16 +
           x16 * 17 + x17 * 18 + x18 * 19 + x19 * 20 + x20 * 21 + x21 * 22 + x22 * 23 + x23 * 24 +
           x24 * 25 + x25 * 26 + x26 * 27 + x27 * 28;
}

[[noinline]] static u32 expected(u32 a, u32 b, u32 n) {
    volatile u32 x[28];
    for (u32 i = 0; i < 28; ++i) x[i] = start(i, a, b);
    u32 sum = (u8)b;
    for (u32 i = 0; i < 28; ++i) sum += x[(i + n) % 28] * (i + 1);
    return sum;
}

global i32 test_entry() {
    for (volatile u32 n = 1; n < 40; n += 7)
        if (rotate(n * 3, n + 250, n) != expected(n * 3, n + 250, n)) return (i32)n;
    return 0;
}
