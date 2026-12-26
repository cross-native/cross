// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The constant part of a signed 32-bit index leaves its sign extension and
// joins the displacement, since the sum cannot overflow. A narrower or
// unsigned sum wraps first, and so does a signed one under -fwrapv.

[[noinline]] global i32 neighbors(in const i32 *p, in i32 i) {
    return p[i] + p[i + 1] * 3 + p[i + 2] * 5 + p[i - 1] * 7;
}
[[noinline]] global i32 behind(in const i32 *p, in i32 i) { return p[i + 1]; }
[[noinline]] global void store_pair(in i32 *p, in i32 i, in i32 v) {
    p[i + 2] = v;
    p[i - 3] = v + 1;
}
[[noinline]] global i32 take(in const i32 *a, in const i32 *b, in const i32 *c) { return *a - *b * 2 + *c * 4; }
[[noinline]] global i32 addresses(in const i32 *p, in i32 i) { return take(&p[i], &p[i + 1], &p[i + 2]); }

[[noinline]] global i32 narrow(in const i32 *p, in i8 i) { return p[(i8)(i + 1)]; }
[[noinline]] global iptr signed_offset(in const u8 *p, in i32 i) { return (iptr)&p[i + 1] - (iptr)p; }
[[noinline]] global iptr unsigned_offset(in const u8 *p, in u32 i) { return (iptr)&p[(i32)(i + 1u32)] - (iptr)p; }

// Scaling by four would bring the shift to or past the width of i.
[[noinline]] global i32 masked_word(in const i32 *p, in u32 i) {
    return p[(i << 30) & 15u32];
}
[[noinline]] global i32 masked_wide(in const i32 *p, in u64 i) {
    return p[(i << 63) & 15u64];
}

static i32 cells[300];

global i32 test_entry() {
    for (i32 i = 0; i < 300; i++) cells[i] = i * i;
    if (neighbors(cells, 5) != 25 + 36 * 3 + 49 * 5 + 16 * 7) return 1;
    if (neighbors(&cells[9], -4) != 25 + 36 * 3 + 49 * 5 + 16 * 7) return 2;
    if (behind(&cells[1], -1) != 1 || behind(cells, 6) != 49) return 3;
    store_pair(&cells[10], 1, 70);
    if (cells[13] != 70 || cells[8] != 71) return 4;
    if (addresses(cells, 20) != 400 - 441 * 2 + 484 * 4) return 5;
    // (i8)128 is -128.
    if (narrow(&cells[200], (i8)127) != 72 * 72 || narrow(&cells[200], (i8)3) != 204 * 204) return 6;
    if (signed_offset((const u8 *)cells, 41) != 42 || signed_offset((const u8 *)cells, -9) != -8) return 7;
    if (unsigned_offset((const u8 *)cells, 2147483647u32) != (iptr)(i32)2147483648u32) return 8;
    if (unsigned_offset((const u8 *)cells, 4294967295u32) != 0) return 9;
    if (masked_word(cells, 4u32) != 0 || masked_wide(cells, 2u64) != 0) return 11;
    return 0;
}

// Only defined with -fwrapv.
global i32 wrap_entry() {
    return signed_offset((const u8 *)cells, 2147483647) == (iptr)(-2147483647 - 1) ? test_entry() : 10;
}

global i32 test_main() { return test_entry(); }
