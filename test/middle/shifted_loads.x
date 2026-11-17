// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A truncation of a loaded integer shifted right by whole bytes reads the
// selected bytes as the narrower integer at their offset, in either byte
// order: `high_halves` loads halfwords and `second_bytes` bytes, whether
// the shift is arithmetic or logical. `middle` keeps its word load, as its
// halfword would be misaligned, and `reused` too, as the word has another
// use. test_entry returns zero when every result matches.

struct triple { i16 x; i16 y; i16 z; i16 pad; };

[[noinline]] global void high_halves(in struct triple *to, in const i32 *fixed, in u32 count) {
    for (u32 i = 0u32; i < count; ++i) {
        to[i].x = (i16)(fixed[3u32 * i] >> 16);
        to[i].y = (i16)(fixed[3u32 * i + 1u32] >> 16);
        to[i].z = (i16)(fixed[3u32 * i + 2u32] >> 16);
    }
}

[[noinline]] global u32 second_bytes(in const u32 *words, in u32 count) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < count; ++i) sum = sum + (u32)(u8)(words[i] >> 8);
    return sum;
}

[[noinline]] global u16 middle(in const u32 *word) { return (u16)(*word >> 8); }

[[noinline]] global u32 reused(in const u32 *word) {
    const u32 value = *word;
    return (u32)(u16)(value >> 16) + value;
}

global i32 fixed_values[6] = { 0x12345678, -98304, 0x7fff0001, -1, 65536, -65537 };
global struct triple triples[2];
global u32 words[3] = { 0x11223344u32, 0xffeeddccu32, 0x0000ab00u32 };

global u32 test_entry() {
    high_halves(triples, fixed_values, 2u32);
    if (triples[0].x != 0x1234 || triples[0].y != -2 || triples[0].z != 0x7fff) return 1u32;
    if (triples[1].x != -1 || triples[1].y != 1 || triples[1].z != -2) return 2u32;
    // 0x33 + 0xdd + 0xab.
    if (second_bytes(words, 3u32) != 0x1bbu32) return 3u32;
    if (middle(&words[0]) != 0x2233u16) return 4u32;
    if (reused(&words[1]) != 0xffeeu32 + 0xffeeddccu32) return 5u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
