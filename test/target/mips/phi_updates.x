// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops whose pointers step past the bytes they read, `*at++`: selection
// computes each step before the load through the current pointer. The
// expected values were computed by hand; test_entry returns zero when all
// match, and phi_updates.cmake checks that each step follows that load, so
// that the pointer keeps one register.

[[noinline, runtime_only]]
global u8 *skip_terms(in u8 *at, in i32 wanted) {
    i32 found = 0;
    if (wanted != 0) {
        for (;;) {
            u8 v = *at++;
            if (v != 0u8)
                while (*at++ != 0u8)
                    ;
            v = *at++;
            if (v == 0u8 && ++found == wanted)
                break;
        }
    }
    return at;
}

[[noinline, runtime_only]]
global u8 *past_zero(in u8 *at) {
    while (*at++ != 0u8)
        ;
    return at;
}

[[noinline, runtime_only]]
global void copy_text(in u8 *to, in const u8 *from) {
    for (;;) {
        const u8 c = *from++;
        *to++ = c;
        if (c == 0u8)
            break;
    }
}

global i32 test_entry() {
    u8 text[16] = {5u8, 6u8, 0u8, 0u8, 7u8, 0u8, 8u8, 9u8,
                   0u8, 0u8, 0u8, 3u8, 0u8, 0u8, 0u8, 0u8};
    if (skip_terms(&text[0], 1) != &text[4]) return 1;
    if (skip_terms(&text[0], 2) != &text[10]) return 2;
    if (skip_terms(&text[0], 3) != &text[14]) return 3;
    if (skip_terms(&text[0], 0) != &text[0]) return 4;
    if (past_zero(&text[0]) != &text[3]) return 5;
    if (past_zero(&text[4]) != &text[6]) return 6;
    if (past_zero(&text[11]) != &text[13]) return 7;
    u8 copy[6] = {9u8, 9u8, 9u8, 9u8, 9u8, 9u8};
    copy_text(&copy[0], &text[4]);
    if (copy[0] != 7u8 || copy[1] != 0u8 || copy[2] != 9u8) return 8;
    copy_text(&copy[1], &text[6]);
    if (copy[0] != 7u8 || copy[1] != 8u8 || copy[2] != 9u8 ||
        copy[3] != 0u8 || copy[4] != 9u8) return 9;
    return 0;
}
