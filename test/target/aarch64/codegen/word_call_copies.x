// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
static u32 scramble(in u32 x, in u32 y) {
    return (x + y) ^ (x >> 9);
}

[[noinline, runtime_only]]
global u32 twice(in u32 x, in u32 y) {
    u32 a = scramble(x, y);
    u32 b = scramble(y, a);
    return x ^ b;
}

[[noinline, runtime_only]]
static u64 wide_scramble(in u64 x, in u64 y) {
    return (x + y) ^ (x >> 9);
}

[[noinline, runtime_only]]
global u64 twice_wide(in u64 x, in u64 y) {
    u64 a = wide_scramble(x, y);
    u64 b = wide_scramble(y, a);
    return x ^ b;
}

global u32 test_main() {
    if (twice(123456789u32, 987654321u32) != 2053022448u32) return 1u32;
    if (twice_wide(0xf3edaa0188043000u64, 0x17f098765432ffaau64) !=
        0xd07e1f5482080423u64) return 2u32;
    return 0u32;
}
