// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 packet [[vector_size(32)]];
static packet source[66] [[aligned(32)]];
static packet destination[66] [[aligned(32)]];
static u8 selectors[65] [[aligned(16)]];
static u32 words[65] [[aligned(16)]];
static u32 counts[4];
static f32 samples[65] [[aligned(16)]];
static f32 weights[65] [[aligned(16)]];
static volatile uptr lengths[9] = {0, 1, 2, 3, 4, 5, 7, 64, 65};

[[noinline]] global void add_packets(in packet *dst, in const packet *a,
                                   in const packet *b, in uptr n) {
    for (uptr i = 0; i < n; ++i) dst[i] = a[i] + b[i];
}

[[noinline]] global f32 ordered_sum(in const f32 *a, in const f32 *b, in uptr n) {
    f32 result = -1.0f32;
    for (uptr i = 0; i < n; ++i) result += a[i] * b[i];
    return result;
}

[[noinline]] global u32 sum_words(in const u32 *data, in i32 n) {
    u32 result = 71u32;
    for (i32 i = 0; i < n; ++i) result += data[i];
    return result;
}

[[noinline]] global uptr update_buckets(in u32 *dst, in const u8 *data, in uptr n) {
    uptr i = 0;
    for (; i < n; ++i) dst[data[i]] += 1u32;
    return i;
}

global i32 test_main() {
    for (uptr i = 0; i < 66; ++i) source[i] = (packet)(u32)(i + 1);
    for (uptr i = 0; i < 65; ++i) {
        selectors[i] = (u8)((i * 13) & 3);
        words[i] = (u32)selectors[i];
        samples[i] = i % 3 == 0 ? 16777216.0f32 : i % 3 == 1 ? 1.0f32 : -16777216.0f32;
        weights[i] = 2.0f32;
    }
    for (uptr c = 0; c < 9; ++c) {
        const uptr n = lengths[c];
        for (uptr i = 0; i < 66; ++i) destination[i] = (packet)99u32;
        add_packets(destination, source, source, n);
        for (uptr i = 0; i < 66; ++i) {
            for (uptr lane = 0; lane < 8; ++lane) {
                if (destination[i][lane] != (i < n ? (u32)(2 * (i + 1)) : 99u32)) return 1;
            }
        }

        // An odd tail may read an element written by the preceding group.
        destination[0] = (packet)23u32;
        add_packets(&destination[1], destination, source, n);
        u32 running = 23u32;
        for (uptr i = 0; i < n; ++i) {
            running += (u32)(i + 1);
            if (destination[i + 1][5] != running) return 2;
        }

        u32 expected_counts[4] = {0, 0, 0, 0};
        u32 total = 71u32;
        f32 product = -1.0f32;
        const volatile u8 *bytes = selectors;
        const volatile f32 *a = samples;
        const volatile f32 *b = weights;
        for (uptr i = 0; i < n; ++i) {
            const u8 byte = bytes[i];
            ++expected_counts[byte];
            total += byte;
            product += a[i] * b[i];
        }
        for (uptr i = 0; i < 4; ++i) counts[i] = 0u32;
        if (update_buckets(counts, selectors, n) != n) return 3;
        for (uptr i = 0; i < 4; ++i) if (counts[i] != expected_counts[i]) return 4;
        if (ordered_sum(samples, weights, n) != product) return 5;
        if (sum_words(words, (i32)n) != total) return 6;
    }
    if (sum_words(words, -1) != 71u32) return 7;
    return 0;
}
