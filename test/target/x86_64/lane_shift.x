// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The shift sees a cast of the loaded lane. Each sum accumulates in
// the original storage type, whose signedness is opposite to the shift.
[[noinline]] global u32 arithmetic(in const u32 *p, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) s += (u32)((i32)p[i] >> 5);
    return s;
}

[[noinline]] global i32 logical(in const i32 *p, in uptr n) {
    i32 s = 0;
    for (uptr i = 0; i < n; ++i) s += (i32)((u32)p[i] >> 5);
    return s;
}

static u32 words[16];
static i32 signed_words[16];
global u32 test_main() {
    words[1] = 0xffffffe0u32;
    signed_words[1] = -32;
    return (arithmetic(words, 16) != 0xffffffffu32) + 2 * (logical(signed_words, 16) != 134217727);
}
