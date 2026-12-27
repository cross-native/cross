// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 input = 0x9012abcd;

[[noinline]] global u64 pack(u32 a, u32 b) { return ((u64)a << 32) | b; }
[[noinline]] global u128 pack_four(u64 a, u64 b) { return (u128)b | ((u128)a << 64); }
[[noinline]] global u64 combine(u64 a, u32 b) { return (a ^ ((u64)b << 32)) & 0xffffffffffff0000u64; }

global i32 test_main() {
    u32 a = input;
    u64 x = pack(a, a + 7);
    if (x != 0x9012abcd9012abd4u64) return 1;
    u128 y = pack_four(x, x + 23);
    if ((u64)(y >> 64) != x || (u64)y != x + 23) return 2;
    if (combine(x, 0xffffffffu32) != 0x6fed543290120000u64) return 3;
    return 0;
}
