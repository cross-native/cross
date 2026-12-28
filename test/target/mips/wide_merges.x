// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The conversion of a table entry builds its exponent in 64 bits. The test
// in front of the loop decides the one inside, whose copies then share the
// shift count, a wide constant on a machine with 32-bit registers.

static i32 words[33];
static const u64 table[4] = { 0xb8b25c0d726bf578, 62, 3, 9 };

[[noinline, runtime_only]]
global i32 fill(u32 a, u32 b, u32 c) {
    f64 values[16];
    i32 *p = &words[c % 9];
    values[10] = -7.0;
    if (a < (b * 9)) { }
    for (i32 i = 15; i-- > 0;) {
        if (a & 4) continue;
        values[i] = (table[1] & 1023);
        p[i] = b - i;
    }
    return (i32)values[10];
}

global i32 test_entry() {
    if (fill(0, 100, 3) != 62) return 1;
    if (words[3] != 100 || words[17] != 86 || words[2] != 0) return 2;
    if (fill(4, 200, 3) != -7) return 3;
    return words[3] == 100 ? 0 : 4;
}
