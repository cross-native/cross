// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global void fill_bytes(u8 *p, u8 value) {
    for (i32 i = 0; i < 64; ++i) p[i] = value;
}

[[noinline, runtime_only]]
global void observed_bytes(volatile u8 *p, u8 value) {
    for (i32 i = 0; i < 64; ++i) p[i] = value;
}

[[noinline, runtime_only]]
global void fill_halves(u16 *p) {
    for (u32 i = 1; i != 14; ++i) p[i] = 0xa5a5u16;
}

[[noinline, runtime_only]]
global void fill_words(u32 *p) {
    for (i32 i = 0; i <= 14; ++i) p[i] = 0;
}

[[noinline, runtime_only]]
global void fill_longs(u64 *p) {
    for (uptr i = 0; i < 7; ++i) p[i] = 0x3636363636363636u64;
}

[[noinline, runtime_only]]
global void observed(volatile u32 *p) {
    for (u32 i = 0; i < 15; ++i) p[i] = 0;
}

[[noinline, runtime_only]]
global void no_trips(u32 *p) {
    for (i32 i = 0; i < 0; ++i) p[i] = 10;
}

[[noinline, runtime_only]]
global void large_range(u32 *p) {
    for (u32 i = 0; i < 1025; ++i) p[i] = 0;
}

[[noinline, runtime_only]]
global void sequence(u32 *p) {
    for (u32 i = 0; i < 15; ++i) p[i] = i + 1;
}

[[noinline, runtime_only]]
global void strided(u32 *p) {
    for (u32 i = 0; i < 15; ++i) p[2 * i] = 0;
}

[[noinline, runtime_only]]
global void records(u32 *p) {
    for (u32 i = 0; i < 15; ++i) p[i] = 0x11223344u32;
}

global u32 space[1027];

global u32 test_entry() {
    u8 a[66];
    u16 b[15];
    u64 c[9];
    a[0] = 1; a[65] = 2;
    b[0] = 3; b[14] = 4;
    c[0] = 5; c[8] = 6;
    fill_bytes(&a[1], 183u8);
    fill_halves(&b[0]);
    fill_longs(&c[1]);
    if (a[0] != 1 || a[65] != 2 || b[0] != 3 || b[14] != 4 ||
        c[0] != 5 || c[8] != 6) return 1;
    for (u32 i = 1; i <= 64; ++i) if (a[i] != 183) return 2;
    observed_bytes(&a[1], 47u8);
    for (u32 i = 1; i <= 64; ++i) if (a[i] != 47) return 13;
    if (a[0] != 1 || a[65] != 2) return 14;
    for (u32 i = 1; i <= 13; ++i) {
        if (b[i] != 0xa5a5u16) return 3;
        if (i <= 7 && c[i] != 0x3636363636363636u64) return 4;
    }
    no_trips(0);
    space[0] = 1; space[1026] = 2;
    for (u32 i = 1; i <= 1025; ++i) space[i] = i;
    strided(&space[1]);
    for (u32 i = 1; i <= 30; ++i)
        if (space[i] != ((i & 1u32) ? 0u32 : i)) return 5;
    sequence(&space[1]);
    for (u32 i = 1; i <= 15; ++i) if (space[i] != i) return 6;
    observed(&space[1]);
    for (u32 i = 1; i <= 15; ++i) if (space[i] != 0) return 7;
    records(&space[1]);
    for (u32 i = 1; i <= 15; ++i) if (space[i] != 0x11223344u32) return 8;
    fill_words(&space[1]);
    for (u32 i = 1; i <= 15; ++i) if (space[i] != 0) return 9;
    if (space[16] != 16) return 10;
    large_range(&space[1]);
    for (u32 i = 1; i <= 1025; ++i) if (space[i] != 0) return 11;
    if (space[0] != 1 || space[1026] != 2) return 12;
    return 0;
}

global u32 test_main() {
    return test_entry();
}
