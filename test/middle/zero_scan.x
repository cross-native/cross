// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u16 halves[41];
static u32 words[37];
static u8 bytes[53];
static volatile u32 sample[37];

[[noinline, runtime_only]]
global i32 last() {
    i32 i = 35;
    while (i > 2 && words[i] == 0) --i;
    return i;
}

[[noinline, runtime_only]]
global u32 first() {
    u32 i = 1;
    while (i < 40 && halves[i] == 0) ++i;
    return i;
}

[[noinline, runtime_only]]
global i32 distinct() {
    for (i32 i = 36; i > 1; --i)
        if (words[i]) return i;
    return -1;
}

[[noinline, runtime_only]]
global i32 watch() {
    i32 i = 35;
    while (i > 2 && sample[i] == 0) --i;
    return i;
}

[[noinline, runtime_only]]
global i32 external(const u32 *p) {
    i32 i = 35;
    while (i > 2 && p[i] == 0) --i;
    return i;
}

[[noinline, runtime_only]]
global u32 byte_end() {
    u32 j = 52;
    while (j > 0 && bytes[j] == 0) --j;
    return j;
}

// The actual scan stops early. The bound alone cannot prove safety.
[[noinline, runtime_only]]
global i32 short_object() {
    i32 i = 0;
    while (i < 64 && words[i] == 0) ++i;
    return i;
}

[[noinline, runtime_only]]
global u32 bounded(u32 x) {
    u8 a[53];
    for (u32 i = 0; i < 53; ++i) a[i] = i == x ? 128 : 0;
    u32 j = 52;
    while (j > 0 && !a[j]) --j;
    return j;
}

[[noinline, runtime_only]]
global uptr until_zero(const u8 *p) {
    uptr i = 0;
    while (p[i] != 0) ++i;
    return i;
}

[[noinline, runtime_only]]
global uptr find_half(const u16 *p, uptr n, u16 key) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] == key) return i;
    return n;
}

[[noinline, runtime_only]]
global const u8 *find_char(const u8 *p, uptr n, u8 key) {
    for (uptr i = 0; i < n; ++i)
        if (p[i] == key) return p + i;
    return 0;
}

[[noinline, runtime_only]]
global i32 string_order(const u8 *p, const u8 *q) {
    while (*p && *p == *q) { ++p; ++q; }
    return (i32)*p - (i32)*q;
}

[[noinline, runtime_only]]
global uptr zero_prefix(const u8 *p, uptr n) {
    uptr i = 0;
    while (i < n && p[i] == 0) ++i;
    return i;
}

[[noinline, runtime_only]]
global uptr observe(const volatile u8 *p) {
    uptr i = 0;
    while (p[i] != 0) ++i;
    return i;
}

static u32 word_checks() {
    u8 a[104], b[104];
    u16 h[104];
    for (uptr i = 0; i < 104; ++i) {
        a[i] = b[i] = 1;
        h[i] = 0x8100;
    }
    // Before a hit, one next to zero exercises the direction of
    // borrow propagation. For the halfword XOR the difference is one.
    for (uptr k = 0; k < 8; ++k) {
        for (uptr hit = 0; hit <= 88; ++hit) {
            a[k + hit] = 0;
            h[k + hit] = 0x8101;
            if (until_zero(a + k) != hit || observe(a + k) != hit) return 9;
            if (find_half(h + k, 88, 0x8101) != hit || find_half(h + k, hit, 0x8101) != hit) return 10;
            if (find_char(a + k, 89, 0) != a + k + hit || find_char(a + k, hit, 0)) return 11;
            if (string_order(a + k, b + k) != -1 || string_order(b + 7 - k, a + k) != 1) return 12;
            b[k + hit] = 0;
            if (string_order(a + k, b + k)) return 13;
            a[k + hit] = b[k + hit] = 1;
            h[k + hit] = 0x8100;
        }
    }
    for (uptr j = 0; j < 104; ++j) {
        if (zero_prefix(a, 104) != j) return 14;
        a[j] = 0;
    }
    return 0;
}

global u32 test_entry() {
    if (first() != 40 || last() != 2 || distinct() != -1 || watch() != 2) return 1;
    for (i32 i = 0; i < 37; ++i) {
        sample[i] = words[i] = 0x80000000u32;
        if (short_object() != i) return 6;
        i32 expected = i > 2 && i <= 35 ? i : 2;
        if (last() != expected || watch() != expected || external(words) != expected) return 2;
        if (distinct() != (i > 1 ? i : -1)) return 3;
        sample[i] = words[i] = 0;
    }
    for (u32 i = 0; i < 41; ++i) {
        halves[i] = 0x8000;
        if (first() != (i > 0 && i < 40 ? i : 40)) return 4;
        halves[i] = 0;
    }
    for (u32 i = 0; i < 54; ++i)
        if (bounded(i) != (i < 53 ? i : 0)) return 5;
    if (byte_end()) return 7;
    for (u32 i = 0; i < 53; ++i) {
        bytes[i] = 255;
        if (byte_end() != i) return 8;
        bytes[i] = 0;
    }
    return word_checks();
}

global u32 test_main() {
    return test_entry();
}
