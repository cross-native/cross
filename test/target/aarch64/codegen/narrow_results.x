// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 source_word;

[[noinline]] static u16 upper() { return (u16)(source_word >> 16); }
[[noinline]] static u16 lower() { return (u16)source_word; }
[[noinline]] static u16 either(in bool high) {
    if (high) return (u16)(source_word >> 16);
    return (u16)source_word;
}

[[noinline]] global u32 residue(in u16 divisor) { return (u32)(upper() % divisor); }
[[noinline]] global u32 unproven(in u16 divisor, in bool first) {
    return (u32)(lower() % divisor) + (u32)either(first);
}
[[noinline]] global i32 signed_ratio(in i16 a, in i16 b) { return a / b; }
[[noinline]] global u32 field(in u32 n) { return (u32)(u16)n & 0xff0u32; }

// The unsigned product and shift wrap at 32 bits. Reinterpreting the
// result as signed may set the sign bit when the operands are wide.
[[noinline]] global i32 bounded(in u8 x, in u8 y, in u16 d) {
    return (i32)((((u32)x * (u32)y) << 3) + 11u32) / (i32)d;
}
[[noinline]] global i32 full(in u32 x, in u32 y, in u16 d) {
    return (i32)(((x * y) << 3) + 11u32) / (i32)d;
}

// A narrow copy may share the W view while the full source stays live.
// A simultaneous X view still has to preserve its high half.
[[noinline]] global u64 retain(in u64 input, in u32 *word, in u16 *half) {
    const u32 sum = (u32)input + 0xfee1u32;
    *word = sum;
    *half = (u16)sum;
    return input + (u64)(i64)(i16)sum;
}

// Both the comparison and conversion read the same signed load.
[[noinline, link_name("mixed_half")]] global u32 mixed_half(in const i16 *p) {
    return *p != -1 ? (u32)*p : 1u32;
}

[[noinline, link_name("limited_step")]] global i32 limited_step(in i16 *p, in i16 v, in i16 *saved) {
    if (v > *p) v = *p;
    else if ((i32)v < -(i32)*p) v = (i16)(-(i32)*p);
    *saved = v;
    return (i32)v;
}

[[noinline, link_name("bits_only")]] global void bits_only(in u32 word, in u16 *dest, in u32 n, in u16 mod) {
    u16 h = (u16)(word % (u32)mod);
    for (u32 i = 0; i < n; ++i) {
        h = (u16)((u32)h * 17u32 + 1u32);
        dest[i] = (u16)(h ^ (h << 3));
    }
}
[[noinline, link_name("observe_sign")]] global i32 observe_sign(in u32 word, in u16 *dest) {
    i16 h = (i16)word;
    *dest = (u16)((u32)(u16)h * 17u32 + 1u32);
    return (i32)h / 3;
}

[[noinline, link_name("scaled_steps")]] global u64 scaled_steps(in u64 x, in u64 k, in u64 *saved) {
    const u64 p = x * k;
    *saved = p;
    return (k * (x + 1u64)) ^ ((x - 4u64) * k);
}

[[noinline]] static u16 shifted_sign(in u32 word, in u32 mask) {
    const i32 signed_word = (i16)word;
    return (u16)(mask ^ ((u32)signed_word >> 19));
}

typedef u32 words4 [[vector_size(16)]];
typedef u64 words2 [[vector_size(16)]];
[[noinline, link_name("low_parts")]] global u32 low_parts(in words4 a) {
    return (u32)(u16)a[1] + (u32)(u8)a[3];
}
[[noinline, link_name("whole_part")]] global u64 whole_part(in words2 a, in u16 *low) {
    *low = (u16)a[1];
    return a[1];
}
[[noinline, link_name("mixed_parts")]] global i32 mixed_parts(in words4 a, in u16 *low) {
    *low = (u16)a[2];
    return (i32)(i16)a[2] - (i32)(u16)a[2];
}

[[noinline, link_name("small_bound")]] global bool small_bound(in words4 a) {
    return (u32)(i32)(i16)a[2] <= 319u32;
}
[[noinline, link_name("wide_bound")]] global bool wide_bound(in words4 a) {
    return (u32)(i32)(i16)a[2] <= 65535u32;
}
[[noinline, link_name("bounded_pair")]] global bool bounded_pair(in words4 a) {
    return ((u32)(i32)(i8)a[1] < 90u32) && ((u64)(i64)(i32)a[3] <= 91u64);
}

[[noinline, link_name("select_residue")]] global u32 select_residue(in u32 x, in bool flip) {
    return (u16)(flip ? 65536u32 - x : x);
}
[[noinline, link_name("offset_residue")]] global u32 offset_residue(in u32 x, in bool flip) {
    return (u16)(flip ? 65537u32 - x : x);
}
[[noinline, link_name("wide_residue")]] global u32 wide_residue(in u32 x, in bool flip, in u16 *low) {
    const u32 v = flip ? 65536u32 - x : x;
    *low = (u16)v;
    return v;
}

[[noinline, link_name("read_fields")]] global u32 read_fields(in u32 word, in u32 *low) {
    u32 slice = word >> 7;
    *low = slice & 31u32;
    return (slice & 0x780u32) == 0u32 ? 11u32 : 29u32;
}

[[noinline, link_name("read_wide_fields")]] global u64 read_wide_fields(in u64 word, in u64 *low) {
    u64 slice = word >> 35;
    *low = slice & 63u64;
    return (slice & 0x300u64) == 0u64 ? 1u64 : 9u64;
}

[[noinline, link_name("keep_shift")]] global u32 keep_shift(in u32 word, in u32 *low) {
    u32 slice = word >> 7;
    *low = slice & 31u32;
    return slice;
}

[[noinline, link_name("signed_choices")]] global u32 signed_choices(in bool a, in bool b) {
    u32 x = a ? 9u32 : 0xfffffff7u32;
    u32 y = b ? 0x37u32 : 0xffffffc8u32;
    return x ^ y;
}

global u32 test_main() {
    if (signed_choices(1 != 0, 1 != 0) != 0x3eu32 || signed_choices(1 == 0, 1 != 0) != 0xffffffc0u32 ||
        signed_choices(1 != 0, 1 == 0) != 0xffffffc1u32 || signed_choices(1 == 0, 1 == 0) != 0x3fu32) return 36;

    u32 field_low;
    u64 wide_low;
    if (read_fields(0xf0000880u32, &field_low) != 11u32 || field_low != 17u32) return 31;
    if (read_fields(0x00020f00u32, &field_low) != 29u32 || field_low != 30u32) return 32;
    if (read_wide_fields(0x800001f800000000u64, &wide_low) != 1u64 || wide_low != 63u64) return 33;
    if (read_wide_fields(0x0000180800000000u64, &wide_low) != 9u64 || wide_low != 1u64) return 34;
    if (keep_shift(0xf1000f80u32, &field_low) != 0x1e2001fu32 || field_low != 31u32) return 35;
    source_word = 0xf1288037u32;
    if (residue(257u16) != 56u32 || residue(65535u16) != 61736u32) return 1;
    if (unproven(13u16, 1 != 0) != 61747u32 || unproven(13u16, 0 != 0) != 32834u32) return 2;
    if (signed_ratio((i16)0x8000u16, 3i16) != -10922i32 || signed_ratio(17i16, -4i16) != -4i32) return 3;
    if (field(source_word) != 48u32) return 4;
    if (bounded(255u8, 255u8, 257u16) != 2024i32 || bounded(0u8, 1u8, 10u16) != 1i32) return 5;
    if (full(0x10000000u32, 1u32, 7u16) != -306783376i32 ||
        full(0x20000000u32, 1u32, 7u16) != 1i32) return 6;
    u32 word;
    u16 half;
    if (retain(0x87654321abcde002u64, &word, &half) != 0x87654321abcdbee5u64 ||
        word != 0xabcedee3u32 || half != 0xdee3u16) return 7;
    i16 limit = 97;
    i16 saved;
    if (limited_step(&limit, -120, &saved) != -97 || saved != -97) return 8;
    limit = -13;
    if (limited_step(&limit, 4, &limit) != -13 || limit != -13) return 9;
    u16 trace[5];
    bits_only(0xfedc1234u32, trace, 5, 0xfedfu16);
    if (trace[0] != 9458u16 || trace[1] != 27163u16 || trace[2] != 35732u16 ||
        trace[3] != 5853u16 || trace[4] != 29430u16) return 10;
    if (observe_sign(0xfffd8003u32, &half) != -10921 || half != 0x8034u16) return 11;
    u64 product;
    if (scaled_steps(0xffffffffffffffffu64, 0x871362efabc882a3u64, &product) != 0x5c9f1151a51572d1u64 ||
        product != 0x78ec9d1054377d5du64) return 12;
    if (shifted_sign(0x1234ffffu32, 0xf00du32) != 0xeff2u16 ||
        shifted_sign(0xffff7fffu32, 0x7381u32) != 0x7381u16) return 13;
    words4 lanes = (words4)source_word;
    lanes[1] = 0xfeed1234u32;
    lanes[2] = 0x9087abcdu32;
    lanes[3] = 0xcba98765u32;
    words2 wide = (words2)0u64;
    wide[1] = 0x890123456789bcdeu64;
    if (low_parts(lanes) != 0x1299u32) return 14;
    if (mixed_parts(lanes, &half) != -65536 || half != 0xabcdu16) return 15;
    if (whole_part(wide, &half) != wide[1] || half != 0xbcdeu16) return 16;
    if (small_bound(lanes) || wide_bound(lanes) || bounded_pair(lanes)) return 17;
    lanes[2] = 0x8000013fu32;
    lanes[3] = 91u32;
    if (!small_bound(lanes) || !wide_bound(lanes) || !bounded_pair(lanes)) return 18;
    lanes[2] = 0x80000140u32;
    lanes[3] = 0x80000000u32;
    if (small_bound(lanes) || !wide_bound(lanes) || bounded_pair(lanes)) return 19;
    lanes[1] = 0xffu32;
    lanes[3] = 0u32;
    if (bounded_pair(lanes)) return 20;
    const u32 input = source_word;
    if (select_residue(input, 1 != 0) != 0x7fc9u16 || select_residue(input, 0 != 0) != 0x8037u16) return 21;
    if (offset_residue(input, 1 != 0) != 0x7fcau16 || offset_residue(input, 0 != 0) != 0x8037u16) return 22;
    if (wide_residue(input, 1 != 0, &half) != 0x0ed87fc9u32 || half != 0x7fc9u16) return 23;
    if (wide_residue(input, 0 != 0, &half) != input || half != 0x8037u16) return 24;
    limit = -13;
    if (mixed_half(&limit) != 0xfffffff3u32) return 25;
    limit = -1;
    if (mixed_half(&limit) != 1u32) return 26;
    return 0;
}
