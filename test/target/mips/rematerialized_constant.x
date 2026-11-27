// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later


global volatile u32 observed;

[[abi("o32"), noinline]]
static void record(in u32 word) { observed ^= word; }

[[abi("o32"), noinline]]
global u32 wide_difference_after_call(in u32 a, in u32 b, in u32 c) {
    u64 left = ((u64)a << 32) | (b ^ 0x9e3779b9u32);
    u64 right = ((u64)c << 29) ^ b ^ 0x0123456789abcdefu64;
    u128 mask = (0xfu128 << 113) & (((u128)left << 39) | ((u128)right << 61));
    mask = ~(mask - mask);
    i32 signed_byte = (i32)(i8)a;
    u128 wide = (u128)left << 40;
    record(a);
    wide += mask - ((u128)right << 5);
    u32 shifted = (u32)signed_byte << ((u32)left & 31u32);
    u32 choice = shifted == 0u32 - (a >> 9) ? b :
        (((a & b) == 0 ? a : (u32)signed_byte) >> 9);
    u32 piece = (u32)(wide >> 93);
    u32 mixed = ((u16)c != 0 ? a : b) | (u32)(((u64)b * piece) >> 44);
    return choice ^ piece ^ mixed ^ (u32)signed_byte ^
        (u32)(wide ^ (wide >> 32) ^ (wide >> 64) ^ (wide >> 96)) ^
        (u32)(mask ^ (mask >> 32) ^ (mask >> 64) ^ (mask >> 96));
}

global i32 test_entry() {
    if (wide_difference_after_call(0x1234567u32, 0x9eadbabeu32, 0x2f313337u32) !=
        0x3f419116u32) return 1;
    if (wide_difference_after_call(0x800001ffu32, 0x12345678u32, 0x0u32) !=
        0xbf7e3460u32) return 2;
    if (wide_difference_after_call(0x0u32, 0x0u32, 0x0u32) !=
        0xd9974e8fu32) return 3;
    if (observed != 0x81234498u32) return 4;
    return 0;
}
