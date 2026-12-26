// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Rotating the inner loop gives the shift counts that join the halves of
// `n` a phi of one constant, which stays there without copy propagation.
static i8 steps[12];
static const i32 table[25] = { 3, 5, 0, 0, 0, 7, 0, 0, 0, 11, 0, 0, 0, 13 };

[[noinline]] global u32 walk(u32 kind) {
    u32 value = 1;
    for (u64 i = 0; i < 16; i += 4) {
        switch (kind) {
        case 1:
            i64 n = steps[8];
            for (i64 j = 0; j != n; ++j) value = value * 3 + (u32)table[i + 1];
        }
    }
    return value;
}

[[noinline]] global void set(i32 at, i32 value) { steps[at] = (i8)value; }

global u32 test_main() {
    if (walk(1) != 1 || walk(0) != 1) return 1;
    set(8, 2);
    // Two steps with each of 5, 7, 11 and 13.
    u32 expected = 1;
    for (u32 i = 1; i < 16; i += 4)
        for (u32 j = 0; j < 2; ++j) expected = expected * 3 + (u32)table[i];
    return walk(1) != expected ? 2 : 0;
}
