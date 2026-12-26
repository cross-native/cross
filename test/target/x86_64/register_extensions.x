// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 scan_bytes(in const u8 *p, in u32 n, in u64 miss) {
    for (u32 i = 0u32; i < n; ++i) {
        u8 b = p[i];
        if (b >= 128u8) return (u64)b;
    }
    return miss;
}

[[noinline]] global u64 scan_words(in const u16 *p, in u32 n, in u64 miss) {
    for (u32 i = 0u32; i < n; ++i) {
        u16 w = p[i];
        if (w >= 32768u16) return (u64)w;
    }
    return miss;
}

[[noinline]] global i64 signed_byte(in const u8 *p, in u64 wide, in bool choose) {
    u8 b = *p;
    if (choose) b = (u8)wide;
    return (i64)(i8)b;
}

[[noinline]] global u64 unsigned_word(in u64 wide, in u8 b, in bool replace) {
    u16 w = (u16)wide;
    if (replace) w = (u16)((w & 65280u16) | (u16)b);
    return (u64)w;
}

[[noinline]] global u64 unsigned_dword(in u64 wide, in u32 add, in bool update) {
    u32 lo = (u32)wide;
    if (update) lo += add;
    return (u64)lo;
}

[[noinline]] global i64 signed_dword(in i32 v, in i16 narrow, in bool choose) {
    if (choose) v = (i32)narrow;
    return (i64)v;
}

// The rotate and the mask write the low word only. A high sign
// bit in their result must not introduce a sign extension.
[[noinline]] global u64 rotate_mask(in const u16 *p, in const u16 *q) {
    return (u64)(u16)($::bswap(*p) & *q);
}

global i32 test_entry() {
    u8 bytes[3] = {1u8, 127u8, 254u8};
    u16 words[3] = {1u16, 32767u16, 65534u16};
    u64 wide = 0xabcdef12fedcba80u64;
    if (scan_bytes(bytes, 3u32, wide) != 254u64 || scan_bytes(bytes, 2u32, wide) != wide) return 1;
    if (scan_words(words, 3u32, wide) != 65534u64 || scan_words(words, 0u32, wide) != wide) return 2;
    if (signed_byte(&bytes[2], wide, (bool)0) != -2 || signed_byte(bytes, wide, (bool)1) != -128) return 3;
    if (unsigned_word(wide, 7u8, (bool)1) != 0xba07u64 || unsigned_word(wide, 7u8, (bool)0) != 0xba80u64) return 4;
    if (unsigned_dword(wide, 0x01234581u32, (bool)1) != 1u64 ||
        unsigned_dword(wide, 0u32, (bool)0) != 0xfedcba80u64) return 5;
    if (signed_dword((i32)0x80000001u32, -1i16, (bool)0) != -2147483647i64 ||
        signed_dword(9i32, -12345i16, (bool)1) != -12345i64) return 6;
    if (rotate_mask(&words[1], &words[2]) != 0xff7eu64 ||
        rotate_mask(words, &words[2]) != 0x0100u64) return 7;
    return 0;
}
