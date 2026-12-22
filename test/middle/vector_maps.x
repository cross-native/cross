// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 mix_bytes(u8 *d, const u8 *a, const u8 *b, i32 end) {
    i32 i;
    for (i = 3; i < end; ++i) d[i] = (u8)(a[i] ^ b[i]);
    return i;
}

[[noinline]] global void products(u32 *d, const u32 *a, const u32 *b, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = a[i] * b[i] + 19u32;
}

[[noinline]] global void ordered(u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        d[i] = 17;
        d[i] = (u8)(a[i] ^ 43);
    }
}

[[noinline]] global void volatile_map(volatile u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < n; ++i) d[i] = (u8)(a[i] ^ 65);
}

static u8 left[128], right[128], output[128];

[[noinline]] global void objects() {
    for (u32 i = 0; i < 128; ++i) output[i] = (u8)(left[i] ^ right[i]);
}

[[noinline]] global void too_short(u8 *d, const u8 *a, u32 n) {
    for (u32 i = 0; i < (n & 7u32); ++i) d[i] = (u8)(a[i] ^ 61);
}

[[noinline]] global void distinct(u32 *restrict d, const u32 *a, const u32 *b) {
    for (uptr i = 0; i < 128; ++i) d[i] = a[i] ^ b[i];
}

[[noinline]] global u32 *copy_end(u32 *d, const u32 *a, const u32 *end) {
    while (a != end) { *d = *a; ++d; ++a; }
    return d;
}

[[noinline]] global u32 *count_down(u32 *d, const u32 *a, u32 n) {
    while (n != 0) { *d = *a + 3u32; ++d; ++a; --n; }
    return d;
}

[[noinline]] global uptr two_indices(u32 *d, const u32 *a, uptr n) {
    uptr j = 0;
    for (uptr i = 3; i < n; ++i, ++j) d[j] = a[i] ^ 17u32;
    return j;
}

[[noinline]] global void same_root(u32 *restrict d) {
    u32 *dest = d + 1;
    for (uptr i = 0; i < 128; ++i) dest[i] = d[i] + 1u32;
}

global i32 test_main() {
    u8 actual[344];
    volatile u8 reference[344];
    u32 a[201], b[201], d[201];
    for (i32 i = 0; i < 201; ++i) {
        a[i] = (u32)i * 21323213u32;
        b[i] = (u32)i * 827453u32 + 151u32;
        d[i] = 0;
    }
    for (i32 offset = -64; offset <= 64; ++offset) {
        for (i32 i = 0; i < 344; ++i)
            actual[i] = reference[i] = (u8)(i*131 + offset);
        i32 n = (offset * 27 + 4096) % 201;
        for (i32 j = 3; j < n+3; ++j)
            reference[64+offset+j] = (u8)(reference[64+j] ^ reference[33+j]);
        if (mix_bytes(actual+64+offset, actual+64, actual+33, n+3) != n+3) return 1;
        for (i32 j = 0; j < 344; ++j)
            if (actual[j] != reference[j]) return 2;
        for (i32 j = 0; j < n; ++j) {
            reference[64+offset+j] = 17;
            reference[64+offset+j] = (u8)(reference[64+j] ^ 43);
        }
        ordered(actual+64+offset, actual+64, (u32)n);
        for (i32 j = 0; j < 344; ++j)
            if (actual[j] != reference[j]) return 3;
    }
    if (mix_bytes(actual, actual, actual, -2) != 3) return 4;
    for (uptr n = 0; n <= 200; ++n) {
        products(d, a, b, n);
        for (uptr i = 0; i < n; ++i)
            if (d[i] != a[i]*b[i]+19u32) return 5;
        if (d[n] != 0) return 6;
    }
    for (u32 i = 0; i < 128; ++i) {
        left[i] = (u8)i;
        right[i] = (u8)(i * 17u32);
    }
    objects();
    for (u32 i = 0; i < 128; ++i) if (output[i] != (u8)(left[i] ^ right[i])) return 18;
    distinct(d, a, b);
    for (uptr i = 0; i < 128; ++i) if (d[i] != (a[i] ^ b[i])) return 7;
    same_root(d);
    for (uptr i = 0; i <= 128; ++i) if (d[i] != (u32)i + d[0]) return 8;
    for (uptr n = 0; n <= 200; ++n) {
        if (copy_end(d, a, a + n) != d + n) return 9;
        for (uptr i = 0; i < n; ++i) if (d[i] != a[i]) return 10;
        if (count_down(d, a, (u32)n) != d + n) return 11;
        for (uptr i = 0; i < n; ++i) if (d[i] != a[i] + 3u32) return 12;
        if (two_indices(d, b, n) != (n <= 3 ? 0 : n - 3)) return 13;
        for (uptr i = 3; i < n; ++i) if (d[i-3] != (b[i] ^ 17u32)) return 14;
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
