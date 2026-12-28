// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Selection forms of AArch64: products of extended words (smull, umull,
// smaddl, umaddl, smsubl, umsubl), neg, csneg and csinv, indices that the
// access extends, and the zero register as stored data and as a csel source.
// Also check integer views, carry bits and copies on loop edges. The expected
// values were computed independently of the compiler. test_main returns 0,
// or the number of the failed check.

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
[[noinline]] static u64 product_loaded(in const u32 *a, in const u32 *b, in u64 c) {
    return c + (u64)*a * (u64)*b;
}
[[noinline]] static i64 product_loaded_signed(in const i32 *a, in const i32 *b, in i64 c) {
    return c - (i64)*a * (i64)*b;
}
[[noinline]] static u64 add_top_word(in u64 a, in u64 b) {
    return b + (u64)(u32)(a >> 32u32);
}
[[noinline]] static u64 sub_middle_word(in u64 a, in u64 b) {
    return b - (u64)(u32)(a >> 16u32);
}
[[noinline]] static u64 store_low_word(in u32 *to, in u64 a, in u64 b) {
    const u64 sum = a + b;
    *to = (u32)sum;
    return sum;
}
[[noinline]] static u32 low_bit_mask(in u32 a) { return 0u32 - (a & 1u32); }
[[noinline]] static u64 shifted_bit_mask(in u64 a) { return 0u64 - ((a >> 19u32) & 1u64); }
[[noinline]] static u32 two_bit_negation(in u32 a) { return 0u32 - (a & 3u32); }
[[noinline]] static void masked_bytes(u8 *outp, const u8 *a, const u8 *b, iptr i) {
    outp[i] = (u8)((a[i] + b[i]) & 255);
    outp[i + 1] = (u8)((a[i] - b[i]) & 127);
}

[[noinline]] static u32 add_columns(in u32 *left, in const u32 *right, in u32 count) {
    u32 carry = 0u32;
    for (u32 i = 0; i < count; ++i) {
        const u32 before = left[i];
        const u32 sum = before + right[i];
        const u32 result = sum + carry;
        carry = (u32)(sum < before) | (u32)(result < sum);
        left[i] = result;
    }
    return carry;
}
[[abi("aapcs64"), noinline]] static u32 carried_length(
    in const u8 *values, in u32 count, in u32 limit) {
    u32 best = 0u32;
    u32 at = 0u32;
    for (u32 i = 1; i < count; ++i) {
        if (values[i] != values[best]) continue;
        u32 pos = 0u32;
        while (pos < limit && values[i + pos] == values[pos]) ++pos;
        if (pos > best) {
            best = pos;
            at = i;
            if (best == limit) return (at << 16u32) + best;
        }
    }
    return (at << 16u32) + best;
}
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

[[noinline]] static u32 insert_word(in u32 value) {
    return (value & 7u32) << 17u32;
}

[[noinline]] static u64 insert_doubleword(in u64 value) {
    return (value & 31u64) << 51u32;
}

[[noinline]] static u32 insert_sparse(in u32 value) {
    return (value & 5u32) << 17u32;
}

[[noinline]] static u32 loaded_index(in const u8 *input, in const u32 *table) {
    const u8 index = *input;
    return table[(uptr)index] ^ (u32)index;
}

[[noinline]] static u32 signed_loaded_index(in const i8 *input, in const u32 *table) {
    const i8 index = *input;
    return table[(iptr)index] ^ (u32)(i32)index;
}

[[noinline]] static u32 retest_exit(in const u8 *input, in u32 left, in u8 byte, in u32 hash) {
    while (left != 0u32) {
        if (input[left - 1u32] != byte) break;
        --left;
    }
    if (left == 0u32) hash = hash * 29u32 + (u32)byte;
    return hash;
}

[[noinline]] static void read_words(in u32 *to, in const u32 *from) {
    for (u32 i = 0u32; i < 8u32; ++i) to[i] = from[i];
}

[[noinline]] static u32 distinct_frames(in const u32 *input, in u32 count) {
    u32 left[8];
    u32 right[8];
    read_words(&left[0], input);
    read_words(&right[0], input + 8);
    u32 sum = 0u32;
    const u32 *a = &left[0];
    u32 *b = &right[0];
    for (u32 i = 0u32; i < count; i += 2u32) {
        const u32 first = a[0];
        b[0] = (b[0] ^ first) + sum;
        const u32 second = a[1];
        b[1] = (b[1] ^ second) + b[0];
        sum += b[1];
        a += 2;
        b += 2;
    }
    return sum ^ right[0];
}

[[noinline]] static u32 overlapping(in u32 *dest, in const u32 *source, in u32 seed) {
    dest[0] = seed;
    const u32 value = source[0];
    dest[1] = value + 1u32;
    return value;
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
    const u32 lhs = words[1];
    const u32 rhs = words[2];
    const i32 signed_lhs = (i32)lhs;
    const i32 signed_rhs = (i32)rhs;
    const u64 term = constant_term;
    if (product_loaded(&lhs, &rhs, term) != expected[1][2]) return 20u32;
    if ((u64)product_loaded_signed(&signed_lhs, &signed_rhs, (i64)term) != expected[1][3]) return 21u32;
    if (add_top_word(term, 42u64 + z) != 0x01234591u64) return 22u32;
    if (sub_middle_word(term, 0x100000000u64 + z) != 0xba987655u64) return 23u32;
    if (store_low_word(&table[1], term, 1u64 + z) != 0x0123456789abcdf0u64 ||
        table[1] != 0x89abcdf0u32 || table[2] != 30u32) return 24u32;
    if (low_bit_mask(words[0]) != 0xffffffffu32 || low_bit_mask(words[1]) != 0u32) return 25u32;
    if (shifted_bit_mask(term) != 0xffffffffffffffffu64 || shifted_bit_mask(term >> 11u32) != 0u64) return 26u32;
    if (two_bit_negation(words[3]) != 0xfffffffdu32) return 27u32;
    const u8 partial[7] = {1u8, 2u8, 1u8, 3u8, 1u8, 2u8, 1u8};
    const u8 complete[4] = {1u8, 1u8, 1u8, 1u8};
    if (carried_length(&partial[0], 5u32 + z, 3u32) != 0x00020001u32) return 28u32;
    if (carried_length(&complete[0], 2u32 + z, 3u32) != 0x00010003u32) return 29u32;
    u8 high_byte = 255u8, low_byte = 3u8;
    masked_bytes(&bytes[0], &high_byte, &low_byte, (iptr)z);
    if (bytes[0] != 2u8 || bytes[1] != 124u8) return 41u32;
    u32 add_to[3] = {0xffffffffu32, 0xffffffffu32, 0xffffffffu32};
    const u32 add_by[3] = {1u32, 0u32, 2u32};
    if (add_columns(&add_to[0], &add_by[0], 3u32 + z) != 1u32 ||
        add_to[0] != 0u32 || add_to[1] != 0u32 || add_to[2] != 2u32) return 30u32;
    if (insert_word(words[1] + 3u32) != 0x60000u32 ||
        insert_doubleword(term) != 0x78000000000000u64 ||
        insert_sparse(words[1] + 3u32) != 0x20000u32) return 31u32;
    const u8 index[1] = {2u8};
    const i8 signed_index[1] = {-1i8};
    if (loaded_index(&index[0], &table[0]) != (30u32 ^ 2u32) ||
        signed_loaded_index(&signed_index[0], &table[1]) != (10u32 ^ 0xffffffffu32)) return 32u32;
    const u32 seed = words[0] + 1u32;
    if (retest_exit(&complete[0], 4u32 + z, 1u8, seed) != 59u32 ||
        retest_exit(&partial[0], 4u32 + z, 1u8, seed) != 2u32 ||
        retest_exit(&partial[0], z, 4u8, seed) != 62u32) return 33u32;
    const u32 frame_input[16] = {1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32,
                                 8u32, 7u32, 6u32, 5u32, 4u32, 3u32, 2u32, 1u32};
    if (distinct_frames(&frame_input[0], 4u32 + z) != 43u32) return 34u32;
    if (overlapping(&table[0], &table[0], 15u32 + z) != 15u32 || table[1] != 16u32) return 35u32;
    return 0u32;
}
