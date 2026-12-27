// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 count_ones(const u64 *a, uptr n) {
    u64 sum = 3;
    for (uptr i = 0; i < n; ++i) sum += $::popcount(a[i]);
    return sum;
}

[[noinline]] global void count_ends(u16 *d, const u16 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u16)($::clz(a[i]) + $::ctz(a[i]));
}

[[noinline]] global void count_low(u8 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = (u8)$::ctz(a[i]);
}

[[noinline]] global void reverse_words(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = $::bswap(a[i]);
}

[[noinline]] global void rotate_words(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = $::rotl(a[i], -7) ^ $::rotr(a[i], 40);
}

[[noinline]] global void byte_counts(u8 *d, const u8 *a, uptr n) {
    for (uptr i = 0; i < n; ++i)
        d[i] = (u8)($::popcount(a[i]) + 9u32 * $::clz(a[i]) + $::ctz(a[i]));
}

[[noinline]] global void word_counts(u32 *d, const u32 *a, uptr n) {
    for (uptr i = 0; i < n; ++i) d[i] = $::popcount(a[i]);
}

i32 check_bits() {
    u64 wide[131];
    u32 words[131], result[131];
    u16 halves[131], ends[131];
    u8 low[131];
    u64 sum = 3;
    for (u32 i = 0; i < 131; ++i) {
        words[i] = i % 11 == 0 ? 0 : (0x10234567u32 * i) << (i % 19);
        wide[i] = ((u64)words[i] << 32) | (i % 3 == 0 ? 0 : 1);
        halves[i] = (u16)words[i];
        sum += $::popcount(wide[i]);
    }
    if (count_ones(wide, 131) != sum) return 141;
    count_ends(ends, halves, 131);
    count_low(low, words, 131);
    reverse_words(result, words, 131);
    for (u32 i = 0; i < 131; ++i) {
        if (ends[i] != $::clz(halves[i]) + $::ctz(halves[i])) return 142;
        if (low[i] != $::ctz(words[i])) return 143;
        if (result[i] != $::bswap(words[i])) return 144;
    }
    word_counts(result, words, 131);
    for (u32 i = 0; i < 131; ++i)
        if (result[i] != $::popcount(words[i])) return 146;
    u8 bytes[256], counts[256];
    for (u32 i = 0; i < 256; ++i) bytes[i] = (u8)i;
    byte_counts(counts, bytes, 256);
    for (u32 i = 0; i < 256; ++i) {
        u8 x = (u8)i;
        if (counts[i] != $::popcount(x) + 9u32 * $::clz(x) + $::ctz(x)) return 147;
    }
    rotate_words(result, words, 131);
    for (u32 i = 0; i < 131; ++i) {
        u32 x = words[i];
        if (result[i] != (((x << 25) | (x >> 7)) ^ ((x << 24) | (x >> 8)))) return 145;
    }
    return 0;
}
