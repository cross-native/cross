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
global u32 with_precompute(in u32 x, in u32 y) {
    u32 base = x + y;
    u32 delta = scramble(x, y);
    return (base + delta) ^ (x & y);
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

[[noinline, runtime_only]]
static u32 update_word(in u32 upper, in u32 lower, in u32 index) {
    return (upper * 5u32 + index) | ((lower ^ index) << 13u32);
}

[[noinline, runtime_only]]
global u32 rolling_word(in u64 seed, in uptr count) {
    u32 word = (u32)(seed >> 19);
    u32 digest = 0;
    for (uptr n = 0; n < count; ++n) {
        word = update_word((word >> 13u32) & 255u32, word & 127u32, (u32)n & 15u32);
        digest = digest * 31u32 + word;
    }
    return digest;
}

global u32 test_main() {
    if (twice(123456789u32, 987654321u32) != 2053022448u32) return 1u32;
    if (twice_wide(0xf3edaa0188043000u64, 0x17f098765432ffaau64) !=
        0xd07e1f5482080423u64) return 2u32;
    if (with_precompute(123456789u32, 987654321u32) != 2250868215u32) return 3u32;
    if (rolling_word(0xfeed1234c0c0cafeu64, 0) != 0u32) return 4u32;
    if (rolling_word(0xfeed1234c0c0cafeu64, 37) != 2172789208u32) return 5u32;
    return 0u32;
}
