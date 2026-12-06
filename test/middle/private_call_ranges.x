// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
static u32 wrap_step(in u32 value, in u32 step, in u32 limit) {
    u32 sum = value + step;
    if (sum >= limit) sum -= limit;
    return sum ^ (value & 3u32);
}

[[noinline]]
[[link_name("bounded_pair")]]
static u32 bounded_pair(in u32 a, in u32 b, in u32 step) {
    u32 first = wrap_step(a, step, 1000u32);
    u32 second = wrap_step(b, step + 1u32, 1000u32);
    return ((first & 1023u32) << 16) | ((second ^ a) & 1023u32);
}

[[noinline]]
global u32 narrow_even(in u32 a, in u32 b) {
    return bounded_pair(a & 1022u32, b & 511u32, a & 3u32);
}

[[noinline]]
global u32 narrow_odd(in u32 a, in u32 b) {
    return bounded_pair((a & 511u32) | 512u32, b & 1023u32, b & 7u32);
}

[[noinline]]
static u32 sometimes_wide(in u32 a) {
    return a ^ 23u32;
}

[[noinline]]
global u32 narrow_site(in u32 a) { return sometimes_wide(a & 31u32) | 32u32; }
[[noinline]]
global u32 wide_site(in u32 a) { return (sometimes_wide(a) & 31u32) | 32u32; }

[[noinline, link_name("recursive_sum")]]
static u32 recursive_sum(in u32 n, in u32 a) {
    if (n == 0u32) return a & 63u32;
    return recursive_sum(n - 1u32, (a * 3u32 + 1u32) & 31u32) ^ n;
}

[[noinline]]
global u32 recursive_site(in u32 n, in u32 a) {
    return (recursive_sum(n & 3u32, a & 31u32) & 31u32) | 32u32;
}

[[noinline]]
[[link_name("indirectly_called")]]
static u32 indirectly_called(in u32 a) { return (a & 31u32) | 32u32; }
static u32 (*volatile indirect_target)(in u32 a) = &indirectly_called;

[[noinline]]
global u32 direct_site(in u32 a) { return indirectly_called(a & 31u32) & 63u32; }

[[noinline]]
global u32 externally_called(in u32 a) { return (a & 31u32) | 32u32; }
[[noinline]]
global u32 external_site(in u32 a) { return externally_called(a & 31u32) & 63u32; }

[[noinline, link_name("bounded_compare")]]
static bool bounded_compare(in u32 a) { return a < 65u32; }

[[noinline, link_name("bounded_select")]]
static u32 bounded_select(in u32 a) { return a < 65u32 ? a + 1u32 : a + 23u32; }

[[noinline]]
global u32 bounded_site(in u32 a) {
    return (u32)bounded_compare(a & 63u32) + bounded_select(a & 63u32);
}

[[noinline]]
static u32 bounded_result(in u32 a) { return a & 63u32; }

[[noinline]]
global bool result_compare(in u32 a) { return bounded_result(a) < 65u32; }

[[noinline, link_name("joined_compare")]]
static bool joined_compare(in u32 a) { return a < 65u32; }

[[noinline]]
global bool joined_low(in u32 a) { return joined_compare(a & 63u32); }
[[noinline]]
global bool joined_wide(in u32 a) { return joined_compare(a & 127u32); }

[[noinline, link_name("tail_compare")]]
static bool tail_compare(in u32 a) { return a < 65u32; }

[[noinline]]
static bool tail_site(in u32 a) {
    [[musttail]] return tail_compare(a & 63u32);
}

static u32 expected(in u32 a, in u32 b, in u32 step) {
    u32 x = (a + step) % 1000u32;
    u32 y = (b + step + 1u32) % 1000u32;
    return ((x ^ (a % 4u32)) << 16) + (y ^ (b % 4u32) ^ a);
}

global i32 test_entry() {
    for (u32 i = 0u32; i < 1024u32; ++i) {
        u32 a = i * 9u32 + 7u32;
        u32 b = 1023u32 - i;
        if (narrow_even(a, b) != expected(a & 1022u32, b & 511u32, a & 3u32)) return 1;
        if (narrow_odd(a, b) != expected((a & 511u32) | 512u32, b, b & 7u32)) return 2;
        u32 n = b & 3u32;
        u32 acc = a & 31u32;
        for (u32 j = 0u32; j < n; ++j) acc = acc * 3u32 + 1u32;
        for (u32 j = 1u32; j <= n; ++j) acc = acc ^ j;
        if (recursive_site(b, a) != ((acc & 31u32) + 32u32)) return 3;
        u32 result = ((a ^ 23u32) % 32u32) + 32u32;
        if (narrow_site(a) != result || wide_site(a) != result) return 4;
        u32 low = a % 32u32 + 32u32;
        if (indirect_target(a) != low || direct_site(a) != low || external_site(a) != low) return 5;
        if (bounded_site(a) != (a & 63u32) + 2u32 || !result_compare(a)) return 6;
        if (!joined_low(a) || joined_wide(a) != ((a & 127u32) < 65u32) || !tail_site(a)) return 7;
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
