// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Lanes that a loop fills one at a time start undefined. Selecting between
// such a lane and its value reads it more than once.
typedef i16 halves [[vector_size(4)]];

static u32 seen;

[[noinline]] static u32 filled(u32 state, u32 hash) {
    halves count, value;
    for (i32 j = 0; j < 2; j++) count[j] = (i16)(state >> 11);
    for (i32 j = 0; j < 2; j++) {
        state = state * 1664525 + 1013904223;
        value[j] = (i16)(state >> 7);
    }
    const halves shifted = value >> (count[0] & 15);
    for (i32 j = 0; j < 2; j++) hash = hash * 31 + (u32)shifted[j];
    seen = seen * 33 + hash;
    return hash;
}

global i32 test_main() {
    if (filled(1, 5) != 141662) return 1;
    if (filled(6145, 5) != 59128) return 2;
    return 0;
}

global i32 test_entry() { return test_main(); }
