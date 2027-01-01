// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 input = 9;

[[noinline]] static u32 large_frame(u32 x) {
    volatile u8 a[8193];
    a[x] = 33;
    a[8192] = 11;
    return a[x] + a[8192];
}

global i32 test_main() {
    // Keep caller registers live across a private call that needs an
    // alternate temporary to address its frame.
    u32 a = input, b = input, c = input, d = input;
    u32 e = input, f = input, g = input, h = input;
    u32 i = input, j = input, k = input;
    u32 result = large_frame(a);
    return a + b + c + result + d + e + f + g + h + i + j + k != 143;
}
