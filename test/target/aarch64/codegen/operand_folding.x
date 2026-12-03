// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 words2 [[vector_size(8)]];
typedef u64 longs2 [[vector_size(16)]];

[[noinline]] global u64 swap_pairs(in u64 x) {
    return ((x & 0x00ff00ff00ff00ffu64) << 8) | ((x & 0xff00ff00ff00ff00u64) >> 8);
}
[[noinline]] global u32 swap_after(in u32 x) {
    return ((x >> 8) & 0x00ff00ffu32) ^ ((x << 8) & 0xff00ff00u32);
}
[[noinline]] global words2 swap_short_vector(in words2 x) {
    return ((x >> 8) & 0x00ff00ffu32) | ((x & 0x00ff00ffu32) << 8);
}
[[noinline]] global longs2 swap_long_vector(in longs2 x) {
    return ((x << 8) & 0xff00ff00ff00ff00u64) ^ ((x >> 8) & 0x00ff00ff00ff00ffu64);
}
[[noinline]] global u32 unmatched(in u32 x, in u32 y) {
    return ((x & 0x00ff00ffu32) << 8) | ((y & 0xff00ff00u32) >> 8);
}
[[noinline]] global u32 missing_bit(in u32 x) {
    return ((x & 0x00ff007fu32) << 8) | ((x & 0xff00ff00u32) >> 8);
}

[[noinline]] global u32 add_low(in u32 a, in u32 b) { return (u32)(u8)b + a; }
[[noinline]] global u32 sub_low(in u32 a, in u32 b) { return a - (u32)(i16)b; }
[[noinline]] global u64 sub_word(in u64 a, in i32 b) { return a - (u64)(i64)b; }
[[noinline]] global u64 shifted_low(in u64 a, in u32 b) { return a + ((u64)(i8)b << 4); }
[[noinline]] global u64 large_shift(in u64 a, in u32 b) { return a + ((u64)(i8)b << 5); }
[[noinline]] global u32 sub_left(in u32 a, in u32 b) { return (u32)(u16)b - a; }
[[noinline]] global u32 reused(in u32 a, in u32 b) {
    const u32 low = (u16)b;
    return (a + low) ^ (a * low);
}

[[noinline]] global u64 xor_turn(in u64 a, in u64 b) { return a ^ $::rotl(b, 7u32); }
[[noinline]] global u32 mask_turn(in u32 a, in u32 b) { return $::rotr(a, 3u32) & b; }

[[noinline]] global uptr first_above(in const u64 *p, in uptr n, in u64 limit) {
    uptr i = 0;
    while (i < n && p[i] <= limit) ++i;
    return i;
}

global u64 elements[32] [[aligned(16)]];
[[noinline]] global u64 indexed_sum(in const u64 *p, in uptr count) {
    u64 sum = 0;
    for (uptr i = 0; i < count; ++i) sum += p[i] ^ i;
    return sum;
}

[[noinline]] global u64 sum_stream(in const u64 *p, in uptr count) {
    u64 result = 0;
    for (uptr i = 0; i < count; ++i) result += p[i];
    return result;
}
[[noinline]] global u32 mask_only(in u32 n) {
    u32 result = ~0u32;
    for (u32 i = 0; i < (n & 7u32); ++i) result &= 0x7fffffu32;
    return result;
}

global u32 words[64] [[aligned(16)]];
[[noinline]] global u32 short_stream(in const u32 *p, in u32 count) {
    u32 result = 0;
    for (u32 i = 0; i < (count & 15); ++i) result += p[i] * (i + 1);
    return result;
}
[[noinline]] global u32 repeated_stream(in const u32 *p, in u32 count) {
    u32 result = 0;
    for (u32 i = 0; i < (count & 63); ++i) result += p[i] * (i + 1);
    return result;
}

typedef u16 padded_half [[aligned(16)]];
typedef u32 padded_word [[aligned(16)]];
global padded_half spaced_halves[65];
global padded_word spaced_words[65];
[[noinline]] global void fill_spaced(in padded_half *p, in u32 n, in u16 k) {
    for (u32 i = 0; i < n; ++i) p[i] = k;
}
[[noinline]] global u32 sum_spaced(in const padded_word *p, in u32 n) {
    u32 total = 0;
    for (u32 i = 0; i < n; ++i) total += p[i];
    return total;
}

global u8 bytes[68] [[aligned(16)]];
global u16 halves[68] [[aligned(16)]];
[[noinline]] global void fill_bytes(in u8 *p, in u8 value, in u32 count) {
    for (u32 i = 0; i < count; ++i) p[i] = value;
}
[[noinline]] global void fill_halves(in u16 *p, in u16 value, in u32 count) {
    for (u32 i = 0; i < count; ++i) p[i] = value;
}
[[noinline]] global void fill_volatile(in volatile u16 *p, in u16 value, in u32 count) {
    for (u32 i = 0; i < count; ++i) p[i] = value;
}

volatile u64 input = 0x1032547698badcfeu64;
global i32 test_main() {
    for (uptr i = 0; i < 32; ++i) elements[i] = i;
    if (first_above(elements, 0, 5) != 0 || first_above(elements, 12, 5) != 6 ||
        first_above(elements, 12, 50) != 12) return 16;
    const u64 x = input;
    const u32 w = (u32)x;
    if (xor_turn(x, x) != (x ^ ((x << 7) | (x >> 57)))) return 17;
    if (mask_turn(w, w) != (w & ((w >> 3) | (w << 29)))) return 18;
    if (swap_pairs(x) != 0x32107654ba98fedcu64 || swap_after(w) != 0xba98fedcu32) return 1;
    words2 v;
    v[0] = w;
    v[1] = (u32)(x >> 32);
    const words2 small = swap_short_vector(v);
    if (small[0] != 0xba98fedcu32 || small[1] != 0x32107654u32) return 2;
    longs2 q;
    q[0] = x;
    q[1] = ~x;
    const longs2 wide = swap_long_vector(q);
    if (wide[0] != 0x32107654ba98fedcu64 || wide[1] != ~0x32107654ba98fedcu64) return 3;
    if (unmatched(w, ~w) != 0xba67fe23u32 || missing_bit(w) != 0xba987edcu32) return 4;
    if (add_low(w, w) != w + 254u32 || sub_low(w, w) != w + 8962u32) return 5;
    if (sub_word(x, (i32)w) != x + 0x67452302u64) return 6;
    if (shifted_low(x, w) != x - 32u64 || large_shift(x, w) != x - 64u64) return 7;
    if (sub_left(w, w) != 0xdcfeu32 - w || reused(w, w) != ((w + 0xdcfeu32) ^ (w * 0xdcfeu32))) return 8;
    for (uptr i = 0; i < 32; ++i) elements[i] = (i + 9) * x;
    for (uptr count = 0; count <= 32; ++count) {
        u64 reference = 0;
        for (uptr j = count; j != 0; --j) reference += elements[j - 1] ^ (j - 1);
        if (indexed_sum(elements, count) != reference) return 9;
        u64 total = 0;
        for (uptr j = count; j != 0; --j) total += elements[j - 1];
        if (sum_stream(elements, count) != total) return 12;
        if (mask_only((u32)count) != ((count & 7) == 0 ? ~0u32 : 0x7fffffu32)) return 13;
    }
    for (u32 i = 0; i < 64; ++i) words[i] = 7u32 * i + 11u32;
    for (u32 n = 0; n <= 64; ++n) {
        u32 small = 0, repeated = 0;
        for (u32 j = n & 63; j != 0; --j) {
            const u32 term = words[j - 1] * j;
            repeated += term;
            if (j <= (n & 15)) small += term;
        }
        if (short_stream(words, n) != small || repeated_stream(words, n) != repeated) return 16;
    }
    for (u32 j = 0; j < 65; ++j) ((volatile padded_word *)spaced_words)[j] = j;
    if (sum_spaced(spaced_words, 37) != 666u32) return 14;
    for (u32 j = 0; j < sizeof(spaced_halves); ++j) ((volatile u8 *)spaced_halves)[j] = 0x3a;
    fill_spaced(spaced_halves, 38, 0x7676);
    for (u32 j = 0; j < sizeof(spaced_halves); ++j) {
        const u8 expected = j / 16 < 38 && j % 16 < 2 ? 0x76 : 0x3a;
        if (((volatile u8 *)spaced_halves)[j] != expected) return 15;
    }
    for (u32 count = 0; count <= 65; ++count) {
        const u8 byte = (u8)(count + 1u32);
        const u16 half = (u16)(0xa100u32 + count);
        fill_volatile(halves, 0, 68);
        for (u32 j = 0; j < 68; ++j) ((volatile u8 *)bytes)[j] = 0;
        // Both destinations are naturally aligned but offset from a Q boundary.
        fill_bytes(bytes + 1, byte, count);
        fill_halves(halves + 1, half, count);
        for (u32 j = 0; j < 68; ++j) {
            if (bytes[j] != ((j > 0 && j <= count) ? byte : 0)) return 10;
            if (halves[j] != ((j > 0 && j <= count) ? half : 0)) return 11;
        }
    }
    return 0;
}
