// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// o32 floating values that travel in integer registers arrive as
// sign-extended words on 64-bit CPUs, as 32-bit operations there require.
// The startup's checkers return 0 for a register that is not, and otherwise
// the exclusive or of the words they received.

global u32 check_double(in i32 tag, in f64 value);
global u32 check_single(in i32 tag, in f32 value);

union double_view { f64 value; u64 bits; };
union single_view { f32 value; u32 bits; };

// Read at run time: a negative high word and a low word with bit 31 set.
global u64 double_bits = 0xc004000080000001u64;
global u32 single_bits = 0xc0400001u32;
global f64 double_scale = 1.0;
global f32 single_scale = 1.0f32;

// The startup prints the result as the character '0' + result: 1 passes.
global u32 o32_floating_words_entry() {
    union double_view wide;
    wide.bits = double_bits;
    const f64 product = wide.value * double_scale;
    const u32 words = (u32)(double_bits >> 32u32) ^ (u32)double_bits;
    if (check_double(1i32, product) != words) return 2u32;
    union single_view narrow;
    narrow.bits = single_bits;
    if (check_single(1i32, narrow.value * single_scale) != single_bits) return 3u32;
    return 1u32;
}
