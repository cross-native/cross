// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops whose repeated value or constant arm comes through a pointer to
// const. The scalar keeps its qualifier when a vector lane takes it.

enum { COUNT = 70 };

static i32 left[COUNT];
static i32 right[COUNT];
static i32 chosen[COUNT];
static u32 words[COUNT];
static u32 filled[COUNT];
static const u32 table[4] = { 3u32, 5u32, 7u32, 11u32 };

[[noinline]] global void fill(u32 *to, const u32 *from) {
    u32 value = from[3];
    for (uptr i = 0; i < 64; ++i) to[i] = value;
}

[[noinline]] global void fill_volatile(u32 *to, const volatile u32 *from, uptr count) {
    u32 value = *from;
    for (uptr i = 0; i < count; ++i) to[i] = value;
}

[[noinline]] global void fill_object(u32 *to, uptr at) {
    u32 value = table[at & 3];
    for (uptr i = 0; i < 64; ++i) to[i] = value;
}

[[noinline]] global void choose(i32 *to, const i32 *a, const i32 *b) {
    for (uptr i = 0; i < 64; ++i) to[i] = a[i] > b[i] ? a[i] : 7;
}

[[noinline]] global void limit(i32 *to, const i32 *a, uptr count) {
    for (uptr i = 0; i < count; ++i) to[i] = a[i] > 100 ? 100 : a[i];
}

[[noinline]] global void keep_small(u32 *to, const u32 *a) {
    for (uptr i = 0; i < 64; ++i) to[i] = a[i] < 9u32 ? a[i] : 0u32;
}

[[noinline]] static bool all(const u32 *from, uptr count, u32 value) {
    u32 wrong = 0;
    for (uptr i = 0; i < count; ++i) {
        if (from[i] != value) wrong += 1u32;
    }
    return wrong == 0u32;
}

global u32 test_entry() {
    for (i32 i = 0; i < COUNT; ++i) {
        left[i] = (i * 37) % 211 - 40;
        right[i] = 60 - i;
        words[i] = (u32)(i * 5) % 17u32;
    }
    words[3] = $::runtime(29u32);
    filled[64] = 1u32;
    fill(filled, words);
    if (!all(filled, 64, 29u32) || filled[64] != 1u32) return 1;
    fill_volatile(filled, &words[3], $::runtime((uptr)COUNT));
    if (!all(filled, COUNT, 29u32)) return 2;
    fill_object(filled, $::runtime((uptr)6));
    if (!all(filled, 64, 7u32) || filled[64] != 29u32) return 3;
    choose(chosen, left, right);
    for (i32 i = 0; i < 64; ++i) {
        i32 want = 7;
        if ((i * 37) % 211 - 40 > 60 - i) want = (i * 37) % 211 - 40;
        if (chosen[i] != want) return 4;
    }
    limit(chosen, left, $::runtime((uptr)COUNT));
    for (i32 i = 0; i < COUNT; ++i) {
        i32 want = (i * 37) % 211 - 40;
        if (want > 100) want = 100;
        if (chosen[i] != want) return 5;
    }
    keep_small(filled, words);
    for (i32 i = 0; i < 64; ++i) {
        u32 want = i == 3 ? 29u32 : (u32)(i * 5) % 17u32;
        if (want >= 9u32) want = 0u32;
        if (filled[i] != want) return 6;
    }
    return 0;
}

global u32 test_main() { return test_entry(); }
