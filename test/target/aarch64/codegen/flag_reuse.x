// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bools that cset sets and more than one instruction reads: selects and a
// store, which read the flags that set the bool where they still hold
// (-fmachine-combine). test_main returns 0, or the number of the failed
// check.

volatile u64 zero = 0u64;

[[noinline]] static i32 both_selects(in i32 a, in i32 x, in i32 y) {
    const bool big = a + 0x100000i32 > 0x200000i32;
    const i32 kept = big ? x : y;
    const i32 other = big ? -y : x;
    return kept ^ other;
}

[[noinline]] static i32 stored(in i32 a, in i32 x, in i32 y, in bool *flag) {
    const bool big = a > 7i32;
    *flag = big;
    return big ? x : -y;
}

[[noinline, link_name("pick_bool")]] global i32 pick_bool(in bool a, in i32 x, in i32 y) {
    const i32 k = a ? x : -y;
    if (a) return k + 1i32;
    return k;
}

[[noinline, link_name("pick_word")]] global i32 pick_word(in u32 a, in i32 x, in i32 y) {
    const i32 k = a != 0u32 ? x : -y;
    if ((a & 1u32) != 0u32) return k + 1i32;
    return k;
}

[[noinline, link_name("pick_mask")]] global i32 pick_mask(in u32 a, in i32 x, in i32 y) {
    const i32 k = (a & 3u32) != 0u32 ? x : -y;
    if ((a & 1u32) != 0u32) return k + 1i32;
    return k;
}

[[noinline, link_name("pick_zero")]] global i32 pick_zero(in u32 a, in i32 x, in i32 y) {
    const i32 k = (a & 1u32) != 0u32 ? x : -y;
    if (a != 0u32) return k + 1i32;
    return k;
}

[[noinline, link_name("pick_high")]] global i32 pick_high(in u32 a, in i32 x, in i32 y) {
    const i32 k = (a & 1u32) != 0u32 ? x : -y;
    if ((a & 2u32) != 0u32) return k + 1i32;
    return k;
}

[[noinline, link_name("pick_clobber")]] global i32 pick_clobber(in bool a, in bool b, in i32 x, in i32 y) {
    const i32 k = a ? x : -y;
    const i32 v = b ? y : -k;
    if (a) return v + 1i32;
    return v;
}

[[noinline]] static u32 sign_after_add(in u32 x, in u32 y) {
    const u32 sum = x + y;
    return (i32)sum < 0 ? sum - 1u32 : sum + 1u32;
}

[[noinline]] static u32 tagged(in u32 a, in u32 b, in u32 x, in u32 y) {
    const u32 total = a + b;
    return total ^ ((i32)total < 0 ? x : y);
}

[[noinline]] static u32 borrow(in u32 x, in u32 y) {
    const u32 difference = x - y;
    return x < y ? difference : difference ^ 0x55u32;
}

[[noinline]] static u32 shifted_difference(in u32 x, in u32 y, in u32 z) {
    return z + ((x << 5) - y);
}

[[noinline, link_name("times_three")]] global u64 times_three(in u64 x) {
    return (x << 2) - x;
}

[[noinline, link_name("scale_shared")]] global u64 scale_shared(in u64 x, in u64 *four) {
    u64 three = x * 3u64;
    *four = x << 2;
    return three;
}

[[noinline, link_name("times_nine")]] global u32 times_nine(in u32 x) {
    return x * 9u32;
}

[[noinline, link_name("shift_minus_other")]] global u32 shift_minus_other(in u32 x, in u32 y) {
    return (x << 2) - y;
}

[[noinline]] static i32 compare_half(in i32 x, in i16 y) {
    return (i32)(x < y);
}

// The high word selects between the negated borrow and the zero register.
[[noinline]] static u64 select_borrow(in u64 a, in u64 b, in u32 use_difference) {
    const u128 difference = (u128)a - (u128)b;
    const u128 value = use_difference ? difference : (u128)a;
    return (u64)(value >> 64) ^ (u64)value;
}

[[noinline]] static u64 select_zero(in u64 a, in u64 b, in u32 use_input) {
    const u128 difference = (u128)a - (u128)b;
    const u128 value = use_input ? (u128)a : difference;
    return (u64)(value >> 64) ^ (u64)value;
}

[[noinline, link_name("compare_ranges")]] global i32 compare_ranges(in i32 x) {
    return x > 17 ? 8 : (x < 17 ? -1 : 0);
}

[[noinline, link_name("changed_word")]] global i32 changed_word(in u64 x) {
    if ((i32)x < 0) return 3;
    return (i64)x < 0 ? 11 : 7;
}

[[noinline, link_name("masked")]] global u32 masked(in u32 a, in u32 b, in u32 x, in u32 y) { return !(a & b) ? x : y; }
[[noinline, link_name("masked_byte")]] global u32 masked_byte(in u8 a, in u32 x, in u32 y) { return !a ? x : y; }
[[noinline, link_name("masked_bits")]] global u32 masked_bits(in u32 a) { return (u32)!(a & 6u32); }
[[noinline, link_name("masked_order")]] global u32 masked_order(in u32 a, in u32 b, in u32 x, in u32 y) { return (i32)(a & b) > 0 ? x : y; }
[[noinline, link_name("masked_twice")]] global u32 masked_twice(in u32 a, in u32 b, in u32 x, in u32 *kept) {
    const u32 both = a & b;
    *kept = both;
    return both ? x : 9u32;
}
[[noinline, link_name("cleared_twice")]] global u32 cleared_twice(in u32 a, in u32 b, in u32 x, in u32 *kept) {
    const u32 rest = a & ~b;
    *kept = rest;
    return rest ? x : 9u32;
}

global u32 test_main() {
    u32 kept;
    const u32 none = (u32)zero;
    if (masked(12u32, 3u32 + none, 7u32, 8u32) != 7u32 || masked(12u32, 4u32 + none, 7u32, 8u32) != 8u32 ||
        masked_byte((u8)none, 7u32, 8u32) != 7u32 || masked_byte((u8)(none + 128u32), 7u32, 8u32) != 8u32 ||
        masked_bits(9u32 + none) != 1u32 || masked_bits(4u32 + none) != 0u32 ||
        masked_order(12u32, 4u32 + none, 7u32, 8u32) != 7u32 || masked_order(12u32, 3u32 + none, 7u32, 8u32) != 8u32 ||
        masked_order(0x80000004u32, 0x80000000u32 + none, 7u32, 8u32) != 8u32) return 34;
    if (masked_twice(12u32, 6u32 + none, 5u32, &kept) != 5u32 || kept != 4u32 ||
        masked_twice(12u32, 3u32 + none, 5u32, &kept) != 9u32 || kept != 0u32 ||
        cleared_twice(12u32, 6u32 + none, 5u32, &kept) != 5u32 || kept != 8u32 ||
        cleared_twice(12u32, 12u32 + none, 5u32, &kept) != 9u32 || kept != 0u32) return 35;
    u64 four;
    if (scale_shared(0x8000000000000005u64, &four) != 0x800000000000000fu64 || four != 20u64) return 33;
    if (times_three(0x8000000000000001u64) != 0x8000000000000003u64 ||
        times_nine(0x80000001u32) != 0x80000009u32 ||
        shift_minus_other(7u32, 11u32) != 17u32) return 32;
    if (compare_ranges(18) != 8 || compare_ranges(17) != 0 || compare_ranges(-99) != -1 ||
        changed_word(0x8000000000000001u64) != 11 || changed_word(0x80000000u64) != 3 ||
        changed_word(0x7fffffffu64) != 7) return 31;
    const i32 z = (i32)zero;
    if (pick_bool(z == 0, 6, 3) != 7 || pick_bool(z != 0, 6, 3) != -3) return 36u32;
    // Two is nonzero but its low bit is clear.
    if (pick_word(2u32 + none, 6, 3) != 6 || pick_mask(2u32 + none, 6, 3) != 6) return 37u32;
    if (pick_zero(2u32 + none, 6, 3) != -2 || pick_high(2u32 + none, 6, 3) != -2) return 38u32;
    if (pick_clobber(z == 0, z != 0, 6, 3) != -5) return 39u32;
    if (both_selects(0x100001i32 + z, 6i32 + z, 3i32 + z) != (6i32 ^ -3i32) ||
        both_selects(5i32 + z, 6i32 + z, 3i32 + z) != 5i32) {
        return 1u32;
    }
    bool flag = z != 0i32;
    if (stored(8i32 + z, 4i32 + z, 9i32 + z, &flag) != 4i32 || !flag) return 2u32;
    if (stored(7i32 + z, 4i32 + z, 9i32 + z, &flag) != -9i32 || flag) return 3u32;
    if (sign_after_add(0x7fffffffu32 + (u32)z, 1u32 + (u32)z) != 0x7fffffffu32 ||
        sign_after_add(0x80000000u32 + (u32)z, 0x80000000u32 + (u32)z) != 1u32 ||
        borrow(0u32, 1u32) != 0xffffffffu32 || borrow(3u32, 3u32) != 0x55u32) return 4u32;
    if (shifted_difference(0xffffffffu32 + (u32)z, 3u32 + (u32)z, 4u32 + (u32)z) != 0xffffffe1u32 ||
        compare_half(-2 + z, (i16)(-1 + z)) != 1 || compare_half(70000 + z, (i16)(-32768 + z)) != 0) return 5u32;
    if (tagged(0x7fffffffu32 + (u32)z, 1u32, (u32)z + 15u32, (u32)z + 16u32) != 0x8000000fu32 ||
        tagged(0x80000000u32 + (u32)z, 0x80000000u32, 15u32, 16u32) != 16u32) return 6u32;
    const u64 a = 3u64 + (u64)z, b = 8u64 - (u64)z;
    const u32 no = (u32)z, yes = no + 1u32;
    if (select_borrow(a, b, yes) != 4u64 || select_borrow(a, b, no) != 3u64 ||
        select_zero(a, b, no) != 4u64 || select_zero(a, b, yes) != 3u64 ||
        select_borrow(b, a, yes) != 5u64 || select_zero(b, a, no) != 5u64) return 7u32;
    return 0u32;
}
