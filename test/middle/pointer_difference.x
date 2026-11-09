// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The difference of two pointers into one array divides an exact multiple of
// the element size: element sizes that are powers of two, odd, and both, in
// both directions, from records, arrays, and narrow elements. test_entry
// returns zero when every difference is right, or the number of the first
// wrong one; AArch64 calls it through test_main. It runs with -fno-eval-calls,
// so that the calls run.

struct pair { i32 a; i32 b; };
struct triple { i32 a; i32 b; i32 c; };
struct wide { u8 bytes[40]; };
struct odd { u8 bytes[3]; };
struct five { u8 bytes[5]; };

global struct pair pairs[16];
global struct triple triples[16];
global struct wide wides[16];
global struct odd odds[16];
global struct five fives[16];
global u16 halves[16];

[[noinline]] static iptr pair_difference(in struct pair *p, in struct pair *q) { return p - q; }
[[noinline]] static iptr triple_difference(in struct triple *p, in struct triple *q) { return p - q; }
[[noinline]] static iptr wide_difference(in struct wide *p, in struct wide *q) { return p - q; }
[[noinline]] static iptr odd_difference(in struct odd *p, in struct odd *q) { return p - q; }
[[noinline]] static iptr five_difference(in struct five *p, in struct five *q) { return p - q; }
[[noinline]] static iptr half_difference(in u16 *p, in u16 *q) { return p - q; }
[[noinline]] static u32 opaque(in u32 x) { return x; }

global u32 test_entry() {
    for (u32 i = 0u32; i < 16u32; ++i) {
        for (u32 j = 0u32; j < 16u32; ++j) {
            const iptr expected = (iptr)(i32)opaque(i) - (iptr)(i32)opaque(j);
            if (pair_difference(&pairs[i], &pairs[j]) != expected) return 1u32;
            if (triple_difference(&triples[i], &triples[j]) != expected) return 2u32;
            if (wide_difference(&wides[i], &wides[j]) != expected) return 3u32;
            if (odd_difference(&odds[i], &odds[j]) != expected) return 4u32;
            if (five_difference(&fives[i], &fives[j]) != expected) return 5u32;
            if (half_difference(&halves[i], &halves[j]) != expected) return 6u32;
        }
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
