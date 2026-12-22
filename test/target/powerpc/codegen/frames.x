// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 jump(i32 x) {
    if (x != 0) {
        // The driver repeats the nop to put the other arm out of range.
        $::_nop();
        return 3;
    }
    return 5;
}

[[naked, clobber("r4")]] global u32 leading(u32 n) {
    $::_cntlzw(n, n);
    $::_blr();
}

[[noinline]] global u32 minus(u32 a, u32 b) { return a - b; }
[[noinline]] global u32 via(u32 (*fn)(u32, u32), u32 a, u32 b) { return fn(a, b); }
[[noinline]] global u32 tail(u32 a, u32 b) { [[musttail]] return minus(b, a); }
[[noinline]] global u32 use(volatile u32 *p) { return p[0] + p[1]; }

[[noinline]] global u32 large(u32 n) {
    volatile u32 words[9000];
    words[0] = n;
    words[1] = n + 1u32;
    words[8999] = n - 1u32;
    return use(words) + words[8999];
}

[[noinline]] global u32 dynamic(u32 n) {
    volatile u32 d[n];
    d[0] = n;
    d[1] = n + 1u32;
    d[n - 1u32] = n * 3u32;
    return use(d) + d[n - 1u32];
}

[[noinline]] global i32 aligned(i32 n) {
    [[aligned(64)]] volatile u8 a[21];
    a[3] = (u8)n;
    return (i32)((u32)a & 63u32) + (i32)a[3];
}

global i32 test() {
    if (jump(0) != 5 || jump(1) != 3) return 1;
    if (leading(16u32) != 27u32) return 2;
    if (tail(4u32, 9u32) != 5u32) return 3;
    if (via(&minus, 10u32, 4u32) != 6u32) return 4;
    if (large(32u32) != 96u32) return 5;
    if (dynamic(33u32) != 166u32) return 6;
    if (aligned(14) != 14) return 7;
    return 0;
}
