// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Two cases share an update whose load both of their branches run in a MIPS
// delay slot. The branch that skips the block with the load still needs the
// rest of the update.
struct Cell { i32 first; u8 parts[4]; i64 last; };
struct Cells { struct Cell first[2]; struct Cell parts[2]; u16 last[2]; u64 low; u64 high; };
static u32 seeds[33];
static i8 kinds[8] = { 0 };
static i64 words[16] = { 0 };
static u32 levels[4][4];
static struct Cells cells[4];
static u32 plain_mix(u32 x, i32 y) { return x ^ (u32)y; }
[[noinline]] static u32 far_mix(u32 x, i32 y) { return x ^ (u32)y; }
static u32 (*const pickers[4])(u32, i32) = { far_mix, far_mix, plain_mix, far_mix };
[[noinline]] static u32 through(u32 at, u32 x, i32 y) { return pickers[at & 3](x, y); }

[[noinline]] global u32 mark_words(u32 a, u32 b, u32 c) {
    switch (levels[1][3]) {
    case 0:
        a += through(~seeds[28], a + 4, 1);
    }
    bool flags[24] = { 0 };
    u8 second = 2;
    i16 count = (i16)15;
    for (i16 i = 0; i < count; i++) {
        words[second] = flags[i];
        switch (i & 15) {
        case 1:
        case 8:
            words[i] |= (flags[i] <= 0xff) ? 2147483647 : kinds[4];
        }
        cells[1] = cells[0];
    }
    for (u32 j = 1; j < 3; j += 3) {
    }
    return 1 ^ (u32)(i32)flags[9];
}

global i32 test_entry() {
    if (mark_words(3, 1, 2) != 1) return 1;
    if (words[1] != 2147483647 || words[8] != 2147483647) return 2;
    return words[2] != 0 || words[9] != 0;
}
global i32 test_main() { return test_entry(); }
