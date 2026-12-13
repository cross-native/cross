// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void copy_bytes(in u8 *d, in const u8 *s, in u32 n) {
    for (u32 k = 0; k < n; ++k) d[k] = s[k];
}

[[noinline]] global u32 *copy_words(in u32 *d, in const u32 *s, in u32 n) {
    while (n != 0u32) { *d = *s; ++d; ++s; --n; }
    return d;
}

[[noinline]] global u8 *fill_bytes(in u8 *d, in u8 value, in u32 n) {
    while (n != 0u32) { *d = value; ++d; --n; }
    return d;
}

[[noinline]] global u8 *copy_until(in u8 *d, in const u8 *s, in const u8 *end) {
    while (end != s) { *d = *s; ++d; ++s; }
    return d;
}

[[noinline]] global void fill_until(in u32 *d, in u32 *end, in u32 value) {
    while (d < end) { *d = value; ++d; }
}

typedef u32 Word [[aligned(1), may_alias]];
[[noinline]] global void fill_alias(in Word *d, in uptr n) {
    while (n) { *d++ = 0x47474747u32; --n; }
}

[[noinline]] global void copy_volatile(in volatile u8 *d, in const volatile u8 *s, in u32 n) {
    while (n != 0u32) { *d = *s; ++d; ++s; --n; }
}

static u8 bytes[160];
static volatile u8 reference[160];
static u32 words[160];
static volatile u32 reference_words[160];

global i32 test_main() {
    volatile u8 device[5] = {31, 32, 33, 34, 35};
    copy_volatile(&device[1], &device[0], 4);
    for (u32 i = 0; i < 5u32; ++i) if (device[i] != 31u8) return 5;
    for (uptr n = 0; n <= 39; ++n) {
        for (uptr i = 0; i < 160; ++i) bytes[i] = 19;
        fill_alias((Word *)(bytes + 1), n);
        for (uptr i = 0; i < 160; ++i)
            if (bytes[i] != (i > 0 && i <= n * 4 ? 71 : 19)) return 9;
    }
    for (u32 n = 0; n <= 75u32; ++n) {
        for (u32 shift = 0; shift <= 72u32; ++shift) {
            const u32 src = 41u32;
            const u32 dst = 5u32 + shift;
            for (u32 k = 0; k < 160u32; ++k) {
                const u32 value = k * 70001u32 + n;
                bytes[k] = (u8)value;
                reference[k] = (u8)value;
                words[k] = value;
                reference_words[k] = value;
            }
            copy_bytes(bytes + dst, bytes + src, n);
            if (copy_words(words + dst, words + src, n) != words + dst + n) return 1;
            for (u32 k = 0; k < n; ++k) {
                reference[dst + k] = reference[src + k];
                reference_words[dst + k] = reference_words[src + k];
            }
            for (u32 k = 0; k < 160u32; ++k) {
                if (bytes[k] != reference[k] || words[k] != reference_words[k]) return 2;
            }
            if (copy_until(bytes + dst, bytes + src, bytes + src + n) != bytes + dst + n) return 6;
            for (u32 k = 0; k < n; ++k) reference[dst + k] = reference[src + k];
            for (u32 k = 0; k < 160u32; ++k) if (bytes[k] != reference[k]) return 7;
            fill_until(words + dst, words + dst + n, 0xfedc0000u32 + n);
            fill_until(words + dst + 1u32, words + dst, 0u32);
            for (u32 k = 0; k < n; ++k) reference_words[dst + k] = 0xfedc0000u32 + n;
            for (u32 k = 0; k < 160u32; ++k) if (words[k] != reference_words[k]) return 8;
            if (fill_bytes(bytes + dst, (u8)n, n) != bytes + dst + n) return 3;
            for (u32 k = 0; k < n; ++k) reference[dst + k] = (u8)n;
            for (u32 k = 0; k < 160u32; ++k) if (bytes[k] != reference[k]) return 4;
        }
    }
    return 0;
}
