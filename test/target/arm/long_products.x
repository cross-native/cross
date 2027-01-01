// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 product(u64 x, u64 y) { return x * y; }
[[noinline]] global u64 triple(u64 x) { return x * 3u64; }
[[noinline]] global u64 decimal(u64 x) { return x * 10u64; }
[[noinline]] global u64 halfword(u64 x) { return x * 65535u64; }
[[noinline]] global u64 thousand(u64 x) { return x * 1000u64; }
[[noinline]] global u64 sparse(u64 x) { return x * 65537u64; }
[[noinline]] global u32 top(u32 x) { return (u32)(((u64)x * 65537u64) >> 32); }
[[noinline]] global u64 chain(u32 x, u32 y, u32 z) {
    return ((u64)x * y) ^ ((u64)y * z);
}
global volatile u64 input = 0x87654321fedcba98u64;

global i32 test_main() {
    u64 x = input;
    if (product(x, x + 1u64) != 0x4fa3aee8dc1df4d8u64) return 1;
    if (triple(x) != 0x962fc965fc962fc8u64) return 2;
    if (decimal(x) != 0x49f49f53f49f49f0u64) return 3;
    if (sparse(x) != 0xca8741feb974ba98u64) return 4;
    if (chain((u32)x, (u32)(x >> 32), 0xffffffffu32) != 0x1ae75701ddb6947u64) return 5;
    if (halfword(x) != 0xbbbcbbbabbbb4568u64) return 6;
    if (halfword(0xffffffffffffffffu64) != 0xffffffffffff0001u64) return 7;
    if (thousand(x) != 0xe38e3ccb8e38e1c0u64) return 8;
    if (top(0xffffffffu32) != 65536 || top(65535) != 0 || top(65536) != 1) return 9;
    return 0;
}
