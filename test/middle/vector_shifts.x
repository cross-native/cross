// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A scalar that a vector shifts fills the lanes, at run time and in
// translation.
typedef i16 half8 [[vector_size(16)]];
typedef u32 word4 [[vector_size(16)]];
typedef i32 pair [[vector_size(8)]];

$::static_assert((3u32 << (word4)2)[3] == 12, "a scalar by a vector");
$::static_assert((-16 >> (pair)2)[1] == -4, "a scalar by a vector");

[[noinline]] static void halves(half8 *to, i32 value, const half8 *count) {
    *to = (i16)value << *count;
}

[[noinline]] static void words(word4 *to, u32 value, const word4 *count) {
    *to = value >> *count;
}

[[noinline]] static void pairs(pair *to, i32 value, const pair *count) {
    *to = value >> *count;
}

global i32 test_main() {
    half8 h;
    word4 w;
    pair p;
    for (i32 i = 0; i < 8; ++i) h[i] = (i16)i;
    for (i32 i = 0; i < 4; ++i) w[i] = 3 * (u32)i;
    for (i32 i = 0; i < 2; ++i) p[i] = 5 * i;
    half8 shifted;
    halves(&shifted, 2, &h);
    for (i32 i = 0; i < 8; ++i)
        if (shifted[i] != 2 << i) return 1 + i;
    word4 lower;
    words(&lower, 0xF0F0F0F0, &w);
    for (i32 i = 0; i < 4; ++i)
        if (lower[i] != 0xF0F0F0F0 >> 3 * i) return 11 + i;
    pair sign;
    pairs(&sign, -100, &p);
    return sign[0] == -100 && sign[1] == -4 ? 0 : 21;
}

global i32 test_entry() { return test_main(); }
