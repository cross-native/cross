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

[[noinline]] global u32 narrow_bounds(u32 n) {
    volatile u32 bytes[(i8)n];
    volatile u32 halves[(u16)n];
    bytes[0] = 19u32;
    halves[2] = 7u32;
    return bytes[0] + halves[2];
}

[[noinline, abi("sysv_ppc")]] global u32 take_zero(u32 n "r0") -> "r3" {
    return minus(n, 1u32) + 3u32;
}

[[noinline, abi("sysv_ppc")]] global u32 give_zero(u32 n "r3") -> "r0" {
    return minus(n, 1u32) + 3u32;
}

[[noinline, abi("sysv_ppc")]] global u32 take_address(u32 n "r12") -> "r3" {
    volatile u32 words[9000];
    words[8999] = n;
    return minus(words[8999], 1u32) + 3u32;
}

[[noinline]] global u32 keep_scratch(u32 n "r12") -> "r3" {
    volatile u32 words[17000];
    words[16999] = n;
    return words[16999] + 2u32;
}

[[noinline, abi("sysv_ppc")]] global u32 take_base(u32 n "r31") -> "r3" {
    volatile u32 values[(n & 7) + 2];
    values[0] = n;
    return values[0];
}

[[noinline, abi("sysv_ppc")]] global u32 give_base(u32 n "r3") -> "r31" {
    volatile u32 values[(n & 7) + 2];
    values[1] = n;
    return values[1];
}

[[noinline]] global f64 square_plus_one(f64 a "f2") -> "f3" {
    return a * a + 1.0;
}

[[noinline]] global i32 aligned(i32 n) {
    [[aligned(64)]] volatile u8 a[21];
    a[3] = (u8)n;
    return (i32)((u32)a & 63u32) + (i32)a[3];
}

// Keep an increasing number of values live across the indirect call.
#define LIVE0
#define LIVE1 LIVE0 u32 a = *p;
#define LIVE2 LIVE1 u32 b = *p;
#define LIVE3 LIVE2 u32 c = *p;
#define LIVE4 LIVE3 u32 d = *p;
#define LIVE5 LIVE4 u32 e = *p;
#define LIVE6 LIVE5 u32 f = *p;
#define LIVE7 LIVE6 u32 g = *p;
#define LIVE8 LIVE7 u32 h = *p;
#define LIVE9 LIVE8 u32 i = *p;
#define LIVE10 LIVE9 u32 j = *p;
#define LIVE11 LIVE10 u32 k = *p;
#define LIVE12 LIVE11 u32 l = *p;
#define LIVE13 LIVE12 u32 m = *p;
#define LIVE14 LIVE13 u32 n = *p;
#define LIVE15 LIVE14 u32 o = *p;
#define LIVE16 LIVE15 u32 q = *p;
#define LIVE17 LIVE16 u32 r = *p;
#define LIVE18 LIVE17 u32 s = *p;
#define SUM0 0u32
#define SUM1 SUM0 + a
#define SUM2 SUM1 + b
#define SUM3 SUM2 + c
#define SUM4 SUM3 + d
#define SUM5 SUM4 + e
#define SUM6 SUM5 + f
#define SUM7 SUM6 + g
#define SUM8 SUM7 + h
#define SUM9 SUM8 + i
#define SUM10 SUM9 + j
#define SUM11 SUM10 + k
#define SUM12 SUM11 + l
#define SUM13 SUM12 + m
#define SUM14 SUM13 + n
#define SUM15 SUM14 + o
#define SUM16 SUM15 + q
#define SUM17 SUM16 + r
#define SUM18 SUM17 + s
#define SAVE(N) \
    [[noinline]] global u32 save##N(volatile u32 *p, u32 (*fn)(u32, u32), u32 x) { \
        LIVE##N \
        u32 y = fn(x, 0u32); \
        if (y == 0u32) return SUM##N; \
        return y - (SUM##N); \
    }
#define RUNS(M) M(0) M(1) M(2) M(3) M(4) M(5) M(6) M(7) M(8) M(9) M(10) M(11) M(12) M(13) M(14) M(15) M(16) M(17) M(18)
RUNS(SAVE)

global i32 test() {
    volatile u32 word = 3u32;
#define CHECK(N) \
    if (save##N(&word, &minus, 0u32) != (u32)N * 3u32 || \
        save##N(&word, &minus, 100u32) != 100u32 - (u32)N * 3u32) return 10 + N;
    RUNS(CHECK)
    if (jump(0) != 5 || jump(1) != 3) return 1;
    if (leading(16u32) != 27u32) return 2;
    if (tail(4u32, 9u32) != 5u32) return 3;
    if (via(&minus, 10u32, 4u32) != 6u32) return 4;
    if (large(32u32) != 96u32) return 5;
    if (dynamic(33u32) != 166u32) return 6;
    if (aligned(14) != 14) return 7;
    volatile f64 real = 2.0;
    if (square_plus_one(real) != 5.0) return 9;
    if (take_zero(word) != 5u32) return 30;
    if (give_zero(word) != 5u32) return 31;
    if (take_address(word) != 5u32) return 32;
    if (keep_scratch(word) != 5u32) return 33;
    if (take_base(word) != 3u32) return 34;
    if (give_base(word) != 3u32) return 35;
    if (narrow_bounds(0x80000003u32) != 26u32) return 8;
    return 0;
}
