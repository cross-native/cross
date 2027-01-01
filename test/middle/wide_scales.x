// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Factors of two binary digits, with either sign of the lower one and with
// trailing zeros, beside factors that need a product.
#define SCALE(type, name, factor) \
    [[noinline, runtime_only]] global type name(type x) { return x * (type)(factor); }
SCALE(u64, by3, 3)
SCALE(u64, by5, 5)
SCALE(u64, by7, 7)
SCALE(u64, by10, 10)
SCALE(u64, by24, 24)
SCALE(u64, by31, 31)
SCALE(u64, by65537, 65537)
SCALE(u64, by_half, 0x80000001u64)
SCALE(u64, by_over, 0x100000001u64)
SCALE(u64, by_below, 0xffffffffu64)
SCALE(u64, by_top, 0x8000000000000001u64)
SCALE(u64, by_bottom, 0x7fffffffffffffffu64)
SCALE(u64, by_upper, 0x300000000u64)
SCALE(u64, by100, 100)
SCALE(u64, by_minus3, 0xfffffffffffffffdu64)
SCALE(i64, signed10, 10)
SCALE(i64, signed15, 15)
SCALE(u128, wide3, 3)
SCALE(u128, wide40, 40)
SCALE(u128, wide_over, ((u128)1 << 64) + 1)
[[noinline, runtime_only]] global u64 from_word(u32 x) { return (u64)x * 10; }
[[noinline, runtime_only]] global i64 from_signed(i32 x) { return (i64)x * 10; }
[[noinline, runtime_only]] global u64 digit(u64 x) { return x % 10; }

[[noinline, runtime_only]] u64 product(u64 x, u64 y) { return x * y; }
[[noinline, runtime_only]] u128 wide_product(u128 x, u128 y) { return x * y; }

global i32 test_main() {
    u64 x = 0x9e3779b97f4a7c15;
    for (u32 i = 0; i < 200; ++i) {
        const u64 v = i < 8 ? (u64)i - 4 : i < 72 ? 1u64 << (i - 8) : x;
        if (by3(v) != product(v, 3) || by5(v) != product(v, 5) || by7(v) != product(v, 7)) return 1;
        if (by10(v) != product(v, 10) || by24(v) != product(v, 24) || by31(v) != product(v, 31)) return 2;
        if (by65537(v) != product(v, 65537) || by100(v) != product(v, 100)) return 3;
        if (by_half(v) != product(v, 0x80000001u64) || by_over(v) != product(v, 0x100000001u64)) return 4;
        if (by_below(v) != product(v, 0xffffffffu64) || by_upper(v) != product(v, 0x300000000u64)) return 5;
        if (by_top(v) != product(v, 0x8000000000000001u64) || by_bottom(v) != product(v, 0x7fffffffffffffffu64)) return 6;
        if (by_minus3(v) != product(v, 0xfffffffffffffffdu64)) return 7;
        const i64 s = (i64)v >> 5;
        if (signed10(s) != (i64)product((u64)s, 10) || signed15(s) != (i64)product((u64)s, 15)) return 8;
        const u128 w = ((u128)v << 64) | product(v, x);
        if (wide3(w) != wide_product(w, 3) || wide40(w) != wide_product(w, 40)) return 9;
        if (wide_over(w) != wide_product(w, ((u128)1 << 64) + 1)) return 10;
        if (from_word((u32)v) != product((u32)v, 10) || from_signed((i32)v) != (i64)product((u64)(i64)(i32)v, 10)) return 11;
        if (digit(v) != v - product(v / 10, 10)) return 12;
        x = x * 6364136223846793005u64 + 1442695040888963407u64;
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
