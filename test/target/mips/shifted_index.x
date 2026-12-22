// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u16 halfword_table[64];
global u32 word_table[256];

// Bits 15 and below are clear, so the index is the byte offset
// (mask & 0x3f0000) >> 15.
[[noinline]]
global u32 shifted_halfword(in u32 mask) {
    return (u32)halfword_table[(mask & 0x3f0000u32) >> 16];
}

[[noinline]]
global u32 shifted_word(in u32 mask) {
    return word_table[(mask & 0xff0u32) >> 4];
}

// The shift equals the scale: the byte offset is the masked value itself.
[[noinline]]
global u32 halved_halfword(in u32 even) {
    return (u32)halfword_table[(even & 0x7eu32) >> 1];
}

[[noinline]]
global u32 shifted_wide(in u64 mask) {
    return (u32)halfword_table[(mask & 0x3f00000000u64) >> 32];
}

// Bit 15 may be set, so the index keeps its scale.
[[noinline]]
global u32 unaligned_halfword(in u32 mask) {
    return (u32)halfword_table[(mask & 0x3f8000u32) >> 16];
}

// An index in quads of words is a byte offset with one shift. High bits
// leave the address in both.
[[noinline]]
global u32 quad_word(in u32 quad) {
    return word_table[(quad << 2) + 1u32] - word_table[quad << 2];
}

[[noinline]]
global u32 quad_of(in const u32 *words, in u32 quad) {
    return words[quad << 2];
}

// Only 32 bits of the index reach a 64-bit address.
[[noinline]]
global u32 narrow_quad(in const u32 *words, in u32 quad) {
    return words[(uptr)(u32)(quad << 2)];
}

global u32 test_entry() {
    for (u32 i = 0u32; i < 64u32; i += 1u32) {
        halfword_table[i] = (u16)(i * 977u32 + 3u32);
    }
    for (u32 i = 0u32; i < 256u32; i += 1u32) {
        word_table[i] = i * 0x01000193u32 ^ 0x811c9dc5u32;
    }
    for (u32 i = 0u32; i < 64u32; i += 1u32) {
        const u32 expected = i * 977u32 + 3u32;
        if (shifted_halfword(i << 16 | 0xffc0ffffu32) != expected) return 1u32;
        if (unaligned_halfword(i << 16 | 0xffc08000u32) != expected) return 2u32;
        if (halved_halfword(i << 1 | 0xffffff81u32) != expected) return 3u32;
        if (shifted_wide((u64)i << 32 | 0xffffffc0ffffffffu64) != expected) return 4u32;
    }
    for (u32 i = 0u32; i < 256u32; i += 1u32) {
        if (shifted_word(i << 4 | 0xfffff00fu32) != (i * 0x01000193u32 ^ 0x811c9dc5u32)) {
            return 5u32;
        }
    }
    for (u32 i = 0u32; i < 64u32; i += 1u32) {
        if (quad_of(word_table, i) != word_table[4u32 * i] ||
            quad_word(i) != word_table[4u32 * i + 1u32] - word_table[4u32 * i] ||
            narrow_quad(word_table, i + 0x40000000u32) != word_table[4u32 * i]) return 6u32;
    }
    return 0u32;
}
