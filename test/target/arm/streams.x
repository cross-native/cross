// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 adjacent(const u64 *a, u32 n) {
    return a[n] + a[n + 1];
}

[[noinline]] global u32 first(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *a++; while (--n);
    return h;
}

[[noinline]] global u32 next(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *++a; while (--n);
    return h;
}

[[noinline]] global u32 prior(const u32 *a, u32 n) {
    u32 h = 1;
    do h = h * 5 + *--a; while (--n);
    return h;
}

// A32 has no scaled index for halfwords, so both streams advance.
[[noinline]] global i32 halves(const i16 *a, const i16 *b, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

// The step of an address that `*p++` takes early still folds into the access.
[[noinline]] global void shades(u8 *to, const u8 *from, u32 n) {
    for (; n > 0; n--, from += 3) *to++ = (u8)((from[0] * 77 + from[1] * 150 + from[2] * 29) >> 8);
}

// Two free byte indices still cost an integer update between them.
[[noinline]] global u32 distance(const u8 *a, const u8 *b, i32 n) {
    u32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += a[i] ^ b[i];
    return sum;
}

// Start at a runtime offset. Each new byte depends on a previous output.
[[noinline]] global u8 *decode(u8 *dst, const u8 *src, u32 step, u32 n) {
    for (u32 i = step; i < n; ++i) dst[i] = src[i] + dst[i - step];
    return dst;
}

// The index can wrap before reaching the limit. The subscript stays small.
[[noinline]] global u32 wrapped(const u8 *a, u32 start, u32 end) {
    u32 h = 0;
    for (u32 i = start; i != end; ++i) h = h * 2 + a[i - start];
    return h;
}

struct Pixel [[packed]] { u8 tag; u16 value; };

[[noinline]] global u32 backward(const struct Pixel *a, volatile u8 *dst, u32 n) {
    u32 sum = 0;
    for (u32 i = n; i; --i) {
        dst[i - 1] = a[i - 1].tag;
        sum += a[i - 1].value + dst[i - 1];
    }
    return sum;
}

// The load can reuse the register of its base when there is no writeback.
[[noinline]] global u32 reuse(const u32 *a) {
    return *++a;
}

global struct Pixel pixels[3] = {{1, 300}, {2, 500}, {4, 900}};
global u8 source[6] = {1, 2, 4, 8, 16, 32};
global u8 output[6] = {3, 7, 0, 0, 0, 0};

// A word pair can move its base once. Reversed data registers
// cannot be encoded in the same register list.
[[noinline]] global void fill_pairs(u32 *dst, u32 a, u32 b, u32 n) {
    do {
        dst[0] = a;
        dst[1] = b;
        dst += 2;
    } while (--n);
}

[[noinline]] global u32 pairs(const u32 *src, u32 n) {
    u32 h = 0;
    do {
        h += src[0] - src[1];
        src += 2;
    } while (--n);
    return h;
}

[[noinline]] global void reversed_pairs(u32 *dst, u32 a, u32 b, u32 n) {
    do {
        dst[0] = b;
        dst[1] = a;
        dst += 2;
    } while (--n);
}

global u32 pair_data[6] = {};

global i16 lanes[4] = {-2, 3, 400, -5};
global u8 colors[6] = {255, 255, 255, 1, 2, 3};
global u8 greys[3] = {7, 7, 7};
global u32 data[4] = {2, 3, 4, 5};
global u64 pair[2] = {0x13456789abcdu64, 11};

global i32 test_main() {
    if (adjacent(pair, 0) != 0x13456789abd8u64) return 1;
    if (first(data, 3) != 194 || next(data, 3) != 225) return 2;
    if (halves(lanes, lanes + 1, 3) != -6 + 1200 - 2000 || halves(lanes, lanes, 0) != 0) return 3;
    shades(greys, colors, 2);
    if (greys[0] != 255 || greys[1] != 1 || greys[2] != 7) return 4;
    if (prior(data + 3, 3) != 242) return 5;
    if (distance(source, output, 3) != 11 || distance(source, output, -1)) return 6;
    if (decode(output, source, 2, 1) != output || output[2]) return 7;
    if (decode(output, source, 2, 6) != output || output[4] != 23 || output[5] != 47) return 8;
    if (wrapped(source, 0xfffffffeu32, 2) != 32) return 9;
    if (backward(pixels, output, 3) != 1707 || output[2] != 4 || output[0] != 1) return 10;
    if (reuse(data) != 3) return 11;
    fill_pairs(pair_data, 5, 2, 3);
    if (pairs(pair_data, 3) != 9 || pair_data[4] != 5 || pair_data[5] != 2) return 12;
    reversed_pairs(pair_data, 7, 13, 2);
    return pairs(pair_data, 3) != 15 || pair_data[0] != 13 || pair_data[3] != 7;
}
