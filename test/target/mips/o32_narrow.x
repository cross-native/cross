// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// o32 integers narrower than a word against the GCC unit o32_narrow.c, in
// both call directions: the sender extends them to a word by their type, and
// the receiver relies on that.

global i32 c_take_i8(in i8 x);
global i32 c_take_i16(in i16 x);
global u32 c_take_u8(in u8 x);
global u32 c_take_u16(in u16 x);
global i32 c_take_i8_fifth(in i32 a, in i32 b, in i32 c, in i32 d, in i8 e);
global i8 c_ret_i8(in u32 a);
global i16 c_ret_i16(in u32 a);
global u32 c_calls_cross();

// Read at run time, so no narrow value folds to a constant.
global u32 seed = 0x7fu32;

global i8 cross_ret_i8(in u32 a, in u32 b) { return (i8)(a + b); }
global i16 cross_ret_i16(in u32 a, in u32 b) { return (i16)(a + b); }
global u8 cross_ret_u8(in u32 a, in u32 b) { return (u8)(a + b); }
global i32 cross_take_i8(in i8 x) { return (i32)x; }
global i32 cross_take_i16(in i16 x) { return (i32)x + 1i32; }
global i32 cross_take_i8_fifth(in i32 a, in i32 b, in i32 c, in i32 d, in i8 e) {
    return (i32)e + a + b + c + d;
}

// The startup prints the result as the character '0' + result: 1 passes.
global u32 o32_narrow_entry() {
    const u32 s = seed;
    if (c_take_i8((i8)(s + 1u32)) != -128i32) return 2u32;
    if (c_take_i16((i16)(s << 9u32)) != -512i32) return 3u32;
    if (c_take_u8((u8)(s + 0x80u32)) != 255u32) return 4u32;
    if (c_take_u16((u16)(s << 9u32)) != 0xfe00u32) return 5u32;
    if (c_take_i8_fifth(1i32, 2i32, 3i32, 4i32, (i8)(s + 1u32)) != -118i32) return 6u32;
    if ((i32)c_ret_i8(s + 1u32) + 1i32 != -127i32) return 7u32;
    if ((i32)c_ret_i16(s << 9u32) != -512i32) return 8u32;
    const u32 failed = c_calls_cross();
    return failed == 0u32 ? 1u32 : 10u32 + failed;
}
