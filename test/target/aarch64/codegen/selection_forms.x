// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Selection forms of AArch64: products of extended words (smull, umull,
// smaddl, umaddl, smsubl, umsubl), neg, csneg and csinv, indices that the
// access extends,
// the zero register as stored data and as a csel source, and loads whose
// extension the load already performed. The expected values were computed
// independently of the compiler. test_main returns 0, or the number of the
// failed check.

volatile u32 words[6] = {0x00000001u32, 0xfffffff0u32, 0x80000000u32, 0x7fffffffu32, 0x12345678u32, 0x9abcdef0u32};
volatile u64 constant_term = 0x0123456789abcdefu64;
const u64 expected[6][9] = {
    {0xfffffff0u64, 0xfffffffffffffff0u64, 0x123456889abcddfu64, 0x123456789abcdffu64, 0xf4240u64,
     0xfffffffffffffffdu64, 0xffffffffu64, 0u64, 0u64},
    {0x7ffffff800000000u64, 0x800000000u64, 0x8123455f89abcdefu64, 0x123455f89abcdefu64, 0xf423fff0bdc00u64,
     0x30u64, 0x10u64, 0u64, 0u64},
    {0x3fffffff80000000u64, 0xc000000080000000u64, 0x4123456709abcdefu64, 0x4123456709abcdefu64,
     0x7a12000000000u64, 0x180000000u64, 0x80000000u64, 0u64, 0u64},
    {0x91a2b3bedcba988u64, 0x91a2b3bedcba988u64, 0xa3d70a377777777u64, 0xf8091a2b9be02467u64,
     0x7a11ffff0bdc0u64, 0xfffffffe80000003u64, 0x80000001u64, 0u64, 0u64},
    {0xb00ea4e242d2080u64, 0xf8cc93d6242d2080u64, 0xc242fb5add8ee6fu64, 0x856b191657ead6fu64,
     0x115c71c688e00u64, 0xffffffffc962fc98u64, 0xedcba988u64, 0u64, 0u64},
    {0x9abcdef0u64, 0xffffffff9abcdef0u64, 0x12345682468acdfu64, 0x1234567eeeeeeffu64, 0x9391c70c19c00u64,
     0x12fc96330u64, 0x65432110u64, 0u64, 0u64},
};

[[noinline]] static u64 product_unsigned(in u32 a, in u32 b) { return (u64)a * (u64)b; }
[[noinline]] static i64 product_signed(in i32 a, in i32 b) { return (i64)a * (i64)b; }
[[noinline]] static u64 product_added(in u32 a, in u32 b, in u64 c) { return c + (u64)a * (u64)b; }
[[noinline]] static i64 product_subtracted(in i32 a, in i32 b, in i64 c) { return c - (i64)a * (i64)b; }
[[noinline]] static u64 product_constant(in u32 a) { return (u64)a * 1000000u64; }
[[noinline]] static i64 product_negative(in i32 a) { return (i64)a * -3i64; }
[[noinline]] static u32 negate(in u32 a) { return 0u32 - a; }
[[noinline]] static i32 absolute(in i32 a, in i32 b) {
    const i32 difference = a - b;
    return difference < 0i32 ? -difference : difference;
}
[[noinline]] static u32 invert_if(in u32 a, in u32 c) { return c != 0u32 ? ~a : a; }
[[noinline]] static u64 element_pair(in const u64 *items, in u32 k) {
    const u64 *at = &items[k];
    return at[0] + at[3];
}

[[noinline]] static u32 load_unsigned(in const u32 *items, in u32 k) { return items[k]; }
[[noinline]] static i32 load_signed(in const i32 *items, in i32 k) { return items[k]; }
[[noinline]] static void store_index(in u16 *items, in u32 k, in u16 v) { items[k] = v; }
[[noinline]] static void clear_words(in u32 *word, in u64 *wide) {
    word[1] = 0u32;
    *wide = 0u64;
}
[[noinline]] static void clear_byte(in u8 *bytes) { bytes[2] = 0u8; }
[[noinline]] static u32 select_zero(in u32 a, in u32 b) { return a < b ? a : 0u32; }
[[noinline]] static u32 widened_load(in const u16 *halves, in const i8 *bytes) {
    return (u32)halves[1] + (u32)(i32)bytes[1];
}
[[noinline]] static u64 index_sum(in const u64 *items, in u32 count) {
    u64 sum = 0u64;
    for (u32 i = 0u32; i < count; ++i) sum = sum + items[i];
    return sum;
}

global u32 test_main() {
    for (u32 i = 0u32; i < 6u32; ++i) {
        const u32 a = words[i];
        const u32 b = words[(i + 1u32) % 6u32];
        if (product_unsigned(a, b) != expected[i][0]) return 1u32;
        if ((u64)product_signed((i32)a, (i32)b) != expected[i][1]) return 2u32;
        if (product_added(a, b, constant_term) != expected[i][2]) return 3u32;
        if ((u64)product_subtracted((i32)a, (i32)b, (i64)constant_term) != expected[i][3]) return 4u32;
        if (product_constant(a) != expected[i][4]) return 5u32;
        if ((u64)product_negative((i32)a) != expected[i][5]) return 6u32;
        if ((u64)negate(a) != expected[i][6]) return 7u32;
    }
    u32 table[4] = {10u32, 20u32, 30u32, 40u32};
    const u32 z = words[0] - 1u32;
    if (load_unsigned(&table[0], 2u32 + z) != 30u32) return 8u32;
    if (load_signed(((const i32 *)&table[2]), -1i32 + (i32)z) != 20i32) return 9u32;
    u16 halves[4] = {1u16, 2u16, 3u16, 4u16};
    store_index(&halves[0], 3u32 + z, (u16)(0xfff0u32 + z));
    if (halves[3] != 0xfff0u16 || halves[2] != 3u16) return 10u32;
    u64 wide = 7u64;
    clear_words(&table[0], &wide);
    if (table[1] != 0u32 || table[0] != 10u32 || table[2] != 30u32 || wide != 0u64) return 11u32;
    u8 bytes[4] = {1u8, 0x80u8, 3u8, 4u8};
    clear_byte(&bytes[0]);
    if (bytes[2] != 0u8 || bytes[1] != 0x80u8 || bytes[3] != 4u8) return 12u32;
    if (select_zero(3u32 + z, 4u32 + z) != 3u32 || select_zero(5u32 + z, 4u32 + z) != 0u32) return 13u32;
    if (widened_load(&halves[0], (const i8 *)&bytes[0]) != 2u32 + 0xffffff80u32) return 14u32;
    u64 longs[5] = {1u64, 0x100000000u64, 3u64, 4u64, 5u64};
    if (index_sum(&longs[0], 5u32 + z) != 0x10000000du64 || index_sum(&longs[0], z) != 0u64) return 15u32;
    if (absolute(3i32 + (i32)z, 10i32) != 7i32 || absolute(10i32 + (i32)z, 3i32) != 7i32) return 16u32;
    if (invert_if(0x0f0f0000u32 + z, 1u32) != 0xf0f0ffffu32 || invert_if(5u32 + z, 0u32) != 5u32) return 17u32;
    if (element_pair(&longs[0], 1u32 + z) != 0x100000005u64) return 19u32;
    return 0u32;
}
