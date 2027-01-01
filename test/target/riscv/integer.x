// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, clobber("x5")]] global uptr increment(uptr n) {
    $::_addi(n, n, 1);
    $::_ret();
}

global volatile u32 size = 29;
global volatile i64 numerator = -123456789012345i64;
global volatile u128 big = ((u128)1 << 97) + 97;

[[noinline]] global u32 stack_sum(u32 a, u32 b, u32 c, u32 d, u32 e,
        u32 f, u32 g, u32 h, u32 i, u32 j, in const u8 *p) {
    return a + b + c + d + e + f + g + h + i + j + p[0];
}

[[noinline]] global u128 scale(u128 n, u32 factor) { return n * factor; }

global i32 test_main() {
    if (increment(19) != 20) return 1;
    i64 a = numerator;
    i64 b = size;
    if (a / b != -123456789012345i64 / 29 || a % b != -123456789012345i64 % 29) return 2;
    if (scale(big, size) != ((u128)29 << 97) + 2813) return 3;
    u8 x = 13;
    if (stack_sum(1,2,3,4,5,6,7,8,9,10,&x) != 68) return 4;
    {
        u8 bytes[size];
        bytes[0] = 31;
        if (stack_sum(2,3,4,5,6,7,8,9,10,11,bytes) != 96) return 5;
        if (bytes[0] != 31) return 6;
    }
    return stack_sum(3,4,5,6,7,8,9,10,11,12,&x) != 88;
}
