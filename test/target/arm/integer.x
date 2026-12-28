// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Triple { u32 a, b, c; };
global volatile u32 seed = 0xfedcba98u32;

[[noinline]] global u32 dispatch(u32 n) {
    switch (n) {
        case 1: return seed + 3;
        case 2: return seed - 2;
        case 3: return seed >> 2;
        case 4: return seed * 5;
        case 5: return seed | 15;
        case 6: return seed ^ 32;
        case 7: return seed & 10;
        case 8: return seed << 1;
        default: return 0;
    }
}

global u32 (*volatile entry)(u32) = dispatch;

[[noinline]] global u64 calculate(u32 a, u32 b, u32 c, struct Triple t, u64 n, u32 d) {
    volatile u32 local[18000];
    local[0] = a + b + c;
    local[17999] = t.a + t.b + t.c;
    return (n + local[0] - local[17999]) / d + entry(7) + (a % d);
}

typedef u32 (*Four)(u32, u32, u32, u32);

[[noinline]] global u32 add_four(u32 a, u32 b, u32 c, u32 d) {
    return a + 2 * b + 4 * c + 8 * d;
}

// The indirect destination must survive the restoration of the saved
// registers while the arguments occupy all four volatile core registers.
[[noinline]] global u32 forward(Four f, u32 x) {
    [[musttail]] return f(x + 1, x + 2, x + 3, x + 4);
}

[[noinline]] global bool division(u32 x, u32 y, u32 q, u32 r) {
    return x / y == q && x % y == r;
}

[[noinline]] global bool signed_division(i32 x, i32 y, i32 q, i32 r) {
    return x / y == q && x % y == r;
}

global i32 test_main() {
    if (!division(0, 7, 0, 0) || !division(5, 6, 0, 5)) return 4;
    if (!division(~0u32, 1, ~0u32, 0)) return 5;
    if (!division(~0u32, 0x80000000u32, 1, 0x7fffffffu32)) return 6;
    if (!division(0x80000000u32, 3, 0x2aaaaaaau32, 2)) return 7;
    if (!division(0x10001, 0x10001, 1, 0)) return 8;
    if (!signed_division(-517, 5, -103, -2) || !signed_division(517, -5, -103, 2)) return 9;
    if (!signed_division(-2147483647 - 1, -2, 1073741824, 0)) return 10;
    if (forward(add_four, 2) != 79) return 3;
    struct Triple t = { 1, 3, 5 };
    if (calculate(9, 6, 3, t, 0x1fffffffeu64, 7) != (0x200000007u64 / 7 + 10)) return 1;
    if (entry(3) != 0x3fb72ea6u32 || entry(0) != 0 || entry(9) != 0) return 2;
    return 0;
}
