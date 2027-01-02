// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Registers are short in a loop that calls a routine for its doubles. Half
// of a constant waits in the home of another value, and the loop loads it
// from there, in front of its first pass and behind the call.
static f32 kept[8];
static i16 masks[20] = {2, 2, 0, 8754, 1, 3, 2, 1, 3, 1, 2, 1, -28, -37, 3, 19878, 2, 0, 2, 26};
static f64 terms[12];
static const i8 signs[16] = {0, 2, 32, 2, 53, 0, 0, 2, 2, 2, 0, -110, 120, -111, 0, 1};

[[noinline]] static u32 widen(f64 *to, const f32 *from, u32 n, u32 x) {
    to[n] = (f64)from[n];
    return x;
}
[[noinline]] global u32 added(u32 a, u32 b, u32 c) {
    return c ^ widen(&terms[6], &kept[4], 2, (u32)(i32)((f64)a + 20.0));
}
[[noinline]] global u32 mixed(u32 a, u32 b, u32 c) {
    u64 words[8] = {0, 2, 2, 14, 3, 3, 3, 3};
    u64 *from = (b & 2) ? &words[0] : &words[(i32)(signs[7] != 1 ? (f32)(-37) : (f32)(37)) & 3];
    for (u16 pass = 0; pass <= 2; pass++) {
        u16 end = 15;
        u16 i = 0;
        while (i < end) {
            i64 n = (i64)((from[4] & 15) + 0);
            for (i64 k = 0; k < n; k += 1) {
                a = (u32)(i32)(signs[9] < 0 ? (f64)(11) : (f64)(27));
                from[1] &= pass;
                if (a < (u32)(signs[k] & masks[k])) a = (signs[k] & masks[k]);
            }
            i += 4;
        }
        for (i32 j = 5; j-- > 1;) {
            for (i32 k = 1; k < 2; k += 2) {
                kept[k] = ((words[j + k] ^ masks[k]) & 1023);
                b *= (i32)(terms[k + j] + 1000);
            }
        }
    }
    return a ^ b ^ c ^ (u32)(i32)words[1];
}

global i32 test_main() {
    for (i32 i = 0; i < 12; i++) terms[i] = (f64)(i * 3);
    if (mixed(5, 1, 9) != 2163952144u32 || mixed(7, 2, 0) != 32936987u32 || kept[1] != 0.0f32) return 1;
    kept[6] = 2.5f32;
    return added(7, 0, 1) == 26 && terms[8] == 2.5 ? 0 : 2;
}
global i32 test_entry() { return test_main(); }
