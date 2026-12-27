// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 quotient_first(u32 x, u32 y) {
    return (x / y) ^ (x % y);
}

[[noinline]] global i32 remainder_first(i32 x, i32 y) {
    return (x % y) + (x / y);
}

[[noinline]] global u32 constant_divisor(u32 x) {
    return x / 37;
}

[[atomic]] global i16 narrow = -517;
[[atomic]] global u32 word = 0xffffffffu32;

global i32 test_main() {
    if (quotient_first(0xffffffffu32, 7) != (613566756u32 ^ 3u32)) return 1;
    if (quotient_first(7, 0x80000000u32) != 7) return 2;
    if (remainder_first(-517, 5) != -105) return 3;
    if (remainder_first(517, -5) != -101) return 4;
    if (remainder_first(-2147483647 - 1, -2) != 1073741824) return 5;
    if (constant_divisor(37036) != 1000) return 6;
    narrow %= 5;
    if (narrow != -2) return 7;
    word /= 7;
    if (word != 613566756u32) return 8;
    return 0;
}
