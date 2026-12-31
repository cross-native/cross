// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The comparison's flags outlive the byte that records it.
[[noinline]] global u32 stored(in i32 a, in i32 b, i32 *told) {
    const bool less = a < b;
    *told = less ? 1i32 : 0i32;
    if (less) return 3u32;
    return 7u32 + (u32)a;
}
[[noinline]] global u32 selected(in f64 a) { return a > 0.0f64 ? 5u32 : 9u32; }
[[noinline]] global u32 selected_zero(in f64 a) { return a > 0.0f64 ? 0u32 : 9u32; }
[[noinline]] global u32 selected_pair(in i32 a, in i32 b, i32 *told, in u32 x, in u32 y) {
    const bool equal = a == b;
    *told = equal ? 1i32 : 0i32;
    const u32 first = equal ? x : y;
    const u32 second = equal ? y : x;
    return first * 16u32 + second;
}
// An addition in between leaves its own flags.
[[noinline]] global u32 changed(in i32 a, in i32 b, u32 *sum) {
    const bool less = a < b;
    *sum = *sum + (less ? 1u32 : 0u32);
    if (less) return 3u32;
    return *sum;
}
// Neither number orders a NaN.
[[noinline]] global u32 unordered(in f64 a, in f64 b, i32 *told) {
    const bool same = a == b;
    *told = same ? 1i32 : 0i32;
    return same ? 11u32 : 12u32;
}

// A zero whose own flags are read stays an XOR.
[[noinline]] global u32 matching(const u8 *text, in u32 count, in u32 key) {
    i32 same = 0i32;
    u32 i = 0u32;
    for (; same && i < count; ++i) same = text[i] == (u8)key ? 1i32 : 0i32;
    return same ? i : count + 7u32;
}

global u32 test_entry() {
    i32 told = 9i32;
    if (stored(1i32, 2i32, &told) != 3u32 || told != 1i32) return 1u32;
    if (stored(2i32, 2i32, &told) != 9u32 || told != 0i32) return 2u32;
    if (selected(1.0f64) != 5u32 || selected(0.0f64) != 9u32 || selected(-1.0f64) != 9u32) return 3u32;
    if (selected_zero(1.0f64) != 0u32 || selected_zero(0.0f64) != 9u32) return 4u32;
    if (selected_pair(4i32, 4i32, &told, 2u32, 3u32) != 35u32 || told != 1i32) return 5u32;
    if (selected_pair(4i32, 5i32, &told, 2u32, 3u32) != 50u32 || told != 0i32) return 6u32;
    u32 sum = 6u32;
    if (changed(1i32, 2i32, &sum) != 3u32 || sum != 7u32) return 7u32;
    if (changed(3i32, 2i32, &sum) != 7u32 || sum != 7u32) return 8u32;
    volatile f64 zero = 0.0f64;
    const f64 nan = zero / zero;
    if (selected(nan) != 9u32 || unordered(nan, nan, &told) != 12u32 || told != 0i32) return 9u32;
    if (unordered(1.0f64, 1.0f64, &told) != 11u32 || told != 1i32) return 10u32;
    const u8 text[2] = {3u8, 3u8};
    if (matching(text, 2u32, 3u32) != 9u32) return 11u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
