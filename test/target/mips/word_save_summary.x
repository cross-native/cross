// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

volatile u32 seed = 0x1234u32;
volatile u32 sink = 0u32;

// Under a size goal `busy` keeps every s-register for test_entry, which
// calls it four times, and saves them as words, since `relay`, a weak x32
// function, keeps only their low words. Its summary keeps no more, so
// test_entry holds its doubleword elsewhere across it.
[[noinline]] [[weak]] [[abi("x32")]] global u32 relay(in u32 a) {
    sink = a;
    return a + 1u32;
}

[[noinline]] static u32 busy(in u32 a, in u32 b) {
    const u32 v0 = a + 1u32;
    const u32 v1 = a * 3u32;
    const u32 v2 = a ^ 0x5a5au32;
    const u32 v3 = a - 7u32;
    const u32 v4 = (a << 5) | 1u32;
    const u32 v5 = a * 11u32;
    const u32 v6 = a + 0x777u32;
    const u32 v7 = a ^ b;
    const u32 v8 = a * b;
    const u32 r = relay(b);
    return v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + r;
}

u32 word(in u32 k) { return seed * k + (k << 20); }

u64 wide(in u32 k) { return ((u64)(seed * k) << 32) | (u64)(seed ^ (k << 28)); }

global u32 test_entry() {
    const u32 x0 = word(3u32);
    const u32 x1 = word(5u32);
    const u32 x2 = word(7u32);
    const u32 x3 = word(9u32);
    const u32 x4 = word(11u32);
    const u32 x5 = word(13u32);
    const u32 x6 = word(15u32);
    const u32 x7 = word(17u32);
    const u64 big = wide(21u32);
    u32 sum = 0u32;
    sum = sum + busy(seed, sum);
    sum = sum + busy(seed + 1u32, sum);
    sum = sum + busy(seed + 2u32, sum);
    sum = sum + busy(seed + 3u32, sum);
    if (x0 != word(3u32) || x1 != word(5u32) || x2 != word(7u32)) return 5u32;
    if (x3 != word(9u32) || x4 != word(11u32) || x5 != word(13u32)) return 6u32;
    if (x6 != word(15u32) || x7 != word(17u32)) return 7u32;
    if (big != wide(21u32)) return 8u32;
    if (sum == 0u32) return 9u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
