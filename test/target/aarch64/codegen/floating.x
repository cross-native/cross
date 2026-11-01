// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Scalar floating point: arithmetic with NaNs, signed zeros, and
// infinities; comparisons as values, selects, and branches; conversions at
// the ends of their ranges; constants; memory; values that the allocator
// spills, rotates through PHIs, and keeps across calls; and calls with
// floating arguments, results, and records under both ABIs. test_main
// returns 0, or the number of the failed check.

union bits32 { f32 value; u32 bits; };
union bits64 { f64 value; u64 bits; };

static f32 f32_of(in u32 bits) { union bits32 cell; cell.bits = bits; return cell.value; }
static f64 f64_of(in u64 bits) { union bits64 cell; cell.bits = bits; return cell.value; }
static u32 bits32_of(in f32 value) { union bits32 cell; cell.value = value; return cell.bits; }
static u64 bits64_of(in f64 value) { union bits64 cell; cell.value = value; return cell.bits; }

// Values that compile-time evaluation cannot see, with their bits.
volatile f64 v_one = 1.0;
volatile f64 v_cell64 = 0.0;
volatile f32 v_cell32 = 0.0f32;
volatile i64 v_signed = 0;
volatile u64 v_unsigned = 0u64;

static f64 h64(in f64 x) { v_cell64 = x; return v_cell64; }
static f32 h32(in f32 x) { v_cell32 = x; return v_cell32; }
static i64 hs(in i64 x) { v_signed = x; return v_signed; }
static u64 hu(in u64 x) { v_unsigned = x; return v_unsigned; }

[[noinline]] static f64 add64(in f64 x, in f64 y) { return x + y; }
[[noinline]] static f64 sub64(in f64 x, in f64 y) { return x - y; }
[[noinline]] static f64 mul64(in f64 x, in f64 y) { return x * y; }
[[noinline]] static f64 div64(in f64 x, in f64 y) { return x / y; }
[[noinline]] static f64 neg64(in f64 x) { return -x; }
[[noinline]] static f32 add32(in f32 x, in f32 y) { return x + y; }
[[noinline]] static f32 sub32(in f32 x, in f32 y) { return x - y; }
[[noinline]] static f32 mul32(in f32 x, in f32 y) { return x * y; }
[[noinline]] static f32 div32(in f32 x, in f32 y) { return x / y; }
[[noinline]] static f32 neg32(in f32 x) { return -x; }

// x op y for each operand pair: the result's bits.
struct case64 {
    u64 x;
    u64 y;
    u64 sum;
    u64 difference;
    u64 product;
    u64 quotient;
};

volatile struct case64 cases64[10] = {
    {0x3fb999999999999au64, 0x3fc999999999999au64, 0x3fd3333333333334u64,
     0xbfb999999999999au64, 0x3f947ae147ae147cu64, 0x3fe0000000000000u64},
    // Signed zeros.
    {0x8000000000000000u64, 0x8000000000000000u64, 0x8000000000000000u64,
     0x0000000000000000u64, 0x0000000000000000u64, 0x7ff8000000000000u64},
    {0x8000000000000000u64, 0x0000000000000000u64, 0x0000000000000000u64,
     0x8000000000000000u64, 0x8000000000000000u64, 0x7ff8000000000000u64},
    // Infinities and the default NaN of an invalid operation.
    {0x7ff0000000000000u64, 0xfff0000000000000u64, 0x7ff8000000000000u64,
     0x7ff0000000000000u64, 0xfff0000000000000u64, 0x7ff8000000000000u64},
    {0x3ff0000000000000u64, 0x0000000000000000u64, 0x3ff0000000000000u64,
     0x3ff0000000000000u64, 0x0000000000000000u64, 0x7ff0000000000000u64},
    {0xbff0000000000000u64, 0x0000000000000000u64, 0xbff0000000000000u64,
     0xbff0000000000000u64, 0x8000000000000000u64, 0xfff0000000000000u64},
    // A quiet NaN keeps its sign and payload, a signaling one is quieted,
    // and of two NaNs the first signaling one, otherwise the first one.
    {0x7ff8000000001234u64, 0x3ff0000000000000u64, 0x7ff8000000001234u64,
     0x7ff8000000001234u64, 0x7ff8000000001234u64, 0x7ff8000000001234u64},
    {0x3ff0000000000000u64, 0xfff0000000005678u64, 0xfff8000000005678u64,
     0xfff8000000005678u64, 0xfff8000000005678u64, 0xfff8000000005678u64},
    {0x7ff8000000001111u64, 0x7ff0000000002222u64, 0x7ff8000000002222u64,
     0x7ff8000000002222u64, 0x7ff8000000002222u64, 0x7ff8000000002222u64},
    // Gradual underflow.
    {0x0000000000000001u64, 0x3fe0000000000000u64, 0x3fe0000000000000u64,
     0xbfe0000000000000u64, 0x0000000000000000u64, 0x0000000000000002u64},
};

struct case32 {
    u32 x;
    u32 y;
    u32 sum;
    u32 difference;
    u32 product;
    u32 quotient;
};

volatile struct case32 cases32[5] = {
    {0x3dcccccdu32, 0x3e4ccccdu32, 0x3e99999au32, 0xbdcccccdu32, 0x3ca3d70bu32, 0x3f000000u32},
    {0x80000000u32, 0x00000000u32, 0x00000000u32, 0x80000000u32, 0x80000000u32, 0x7fc00000u32},
    {0x3f800000u32, 0x40400000u32, 0x40800000u32, 0xc0000000u32, 0x40400000u32, 0x3eaaaaabu32},
    {0x7fc01234u32, 0x3f800000u32, 0x7fc01234u32, 0x7fc01234u32, 0x7fc01234u32, 0x7fc01234u32},
    {0x7f7fffffu32, 0x7f7fffffu32, 0x7f800000u32, 0x00000000u32, 0x7f800000u32, 0x3f800000u32},
};

static u32 check_arithmetic() {
    for (u32 i = 0u32; i < 10u32; ++i) {
        const f64 x = f64_of(cases64[i].x);
        const f64 y = f64_of(cases64[i].y);
        // Two NaNs give either one for + and *, whose operands commute.
        const bool commuted = i == 8u32;
        if (!commuted && bits64_of(add64(x, y)) != cases64[i].sum) return 1u32 + i;
        if (bits64_of(sub64(x, y)) != cases64[i].difference) return 11u32 + i;
        if (!commuted && bits64_of(mul64(x, y)) != cases64[i].product) return 21u32 + i;
        if (bits64_of(div64(x, y)) != cases64[i].quotient) return 31u32 + i;
        // Negation changes only the sign bit, also of a signaling NaN.
        if (bits64_of(neg64(x)) != (cases64[i].x ^ 0x8000000000000000u64)) return 41u32 + i;
    }
    for (u32 i = 0u32; i < 5u32; ++i) {
        const f32 x = f32_of(cases32[i].x);
        const f32 y = f32_of(cases32[i].y);
        if (bits32_of(add32(x, y)) != cases32[i].sum) return 51u32 + i;
        if (bits32_of(sub32(x, y)) != cases32[i].difference) return 56u32 + i;
        if (bits32_of(mul32(x, y)) != cases32[i].product) return 61u32 + i;
        if (bits32_of(div32(x, y)) != cases32[i].quotient) return 66u32 + i;
        if (bits32_of(neg32(x)) != (cases32[i].x ^ 0x80000000u32)) return 71u32 + i;
    }
    if (bits32_of(neg32(f32_of(0x7f812345u32))) != 0xff812345u32) return 76u32;
    // Translation-time evaluation gives the NaNs that run time does.
    if (bits64_of($::eval(f64_of(0x7ff8000000001111u64) - f64_of(0x7ff0000000002222u64))) !=
        bits64_of(sub64(f64_of(cases64[8].x), f64_of(cases64[8].y)))) {
        return 77u32;
    }
    if (bits32_of($::eval(f32_of(0x7fc01234u32) / 3.0f32)) !=
        bits32_of(div32(f32_of(cases32[3].x), f32_of(0x40400000u32)))) {
        return 78u32;
    }
    return 0u32;
}

// The relations of x and y, from branches: <, <=, >, >=, ==, !=, !(x < y),
// and !(x >= y) as bits 0 to 7.
[[noinline]] static u32 branches(in f64 x, in f64 y) {
    u32 result = 0u32;
    if (x < y) result = result | 1u32;
    if (x <= y) result = result | 2u32;
    if (x > y) result = result | 4u32;
    if (x >= y) result = result | 8u32;
    if (x == y) result = result | 16u32;
    if (x != y) result = result | 32u32;
    if (!(x < y)) result = result | 64u32;
    if (!(x >= y)) result = result | 128u32;
    return result;
}

// The same relations of f32 values as truth values.
[[noinline]] static u32 values(in f32 x, in f32 y) {
    return (u32)(x < y) | (u32)(x <= y) << 1 | (u32)(x > y) << 2 | (u32)(x >= y) << 3 |
           (u32)(x == y) << 4 | (u32)(x != y) << 5 | (u32)!(x < y) << 6 |
           (u32)!(x >= y) << 7;
}

// The relations through selects of floating values.
[[noinline]] static f64 selects(in f64 x, in f64 y) {
    const f64 a = x < y ? 1.0 : 0.0;
    const f64 b = x <= y ? 2.0 : 0.0;
    const f64 c = x > y ? 4.0 : 0.0;
    const f64 d = x >= y ? 8.0 : 0.0;
    const f64 e = x == y ? 16.0 : 0.0;
    const f64 f = x != y ? 32.0 : 0.0;
    return a + b + c + d + e + f;
}

// The comparisons with zero on either side, and truth values.
[[noinline]] static u32 zeros(in f64 x) {
    u32 result = 0u32;
    if (x < 0.0) result = result | 1u32;
    if (0.0 < x) result = result | 2u32;
    if (x == -0.0) result = result | 4u32;
    if (0.0 >= x) result = result | 8u32;
    if (x) result = result | 16u32;
    if (!x) result = result | 32u32;
    return result;
}

// An integer select by a floating comparison.
[[noinline]] static u64 pick(in f32 x, in f32 y, in u64 a, in u64 b) { return x > y ? a : b; }

volatile u64 relation_cases[9][3] = {
    {0x3ff0000000000000u64, 0x4000000000000000u64, 163u64},
    {0x4000000000000000u64, 0x3ff0000000000000u64, 108u64},
    {0x3ff0000000000000u64, 0x3ff0000000000000u64, 90u64},
    {0x0000000000000000u64, 0x8000000000000000u64, 90u64},
    {0x7ff8000000000000u64, 0x3ff0000000000000u64, 224u64},
    {0x3ff0000000000000u64, 0x7ff8000000000000u64, 224u64},
    {0x7ff8000000000000u64, 0xfff0000000000001u64, 224u64},
    {0x7ff0000000000000u64, 0x7ff0000000000000u64, 90u64},
    {0xfff0000000000000u64, 0x7ff0000000000000u64, 163u64},
};

// Each operand of zeros and its relations.
volatile u64 zero_cases[6][2] = {
    {0x0000000000000000u64, 44u64},
    {0x8000000000000000u64, 44u64},
    {0x3ff0000000000000u64, 18u64},
    {0xbff0000000000000u64, 25u64},
    {0x7ff8000000000000u64, 16u64},
    {0x0000000000000001u64, 18u64},
};

static u32 check_comparisons() {
    for (u32 i = 0u32; i < 9u32; ++i) {
        const f64 x = f64_of(relation_cases[i][0]);
        const f64 y = f64_of(relation_cases[i][1]);
        const u32 expected = relation_cases[i][2];
        if (branches(x, y) != expected) return 80u32 + i;
        if (values(x, y) != expected) return 89u32 + i;
        if (selects(x, y) != (f64)(expected & 63u32)) return 98u32 + i;
        if (pick(x, y, 5u64, 6u64) != ((expected & 4u32) != 0u32 ? 5u64 : 6u64)) return 107u32 + i;
    }
    for (u32 i = 0u32; i < 6u32; ++i) {
        if (zeros(f64_of(zero_cases[i][0])) != zero_cases[i][1]) return 116u32 + i;
    }
    return 0u32;
}

[[noinline]] static i32 to_i32(in f64 x) { return (i32)x; }
[[noinline]] static u32 to_u32(in f64 x) { return (u32)x; }
[[noinline]] static i64 to_i64(in f64 x) { return (i64)x; }
[[noinline]] static u64 to_u64(in f64 x) { return (u64)x; }
[[noinline]] static i32 f32_to_i32(in f32 x) { return (i32)x; }
[[noinline]] static u64 f32_to_u64(in f32 x) { return (u64)x; }
[[noinline]] static i8 to_i8(in f64 x) { return (i8)x; }
[[noinline]] static u8 to_u8(in f32 x) { return (u8)x; }
[[noinline]] static i16 to_i16(in f64 x) { return (i16)x; }
[[noinline]] static u16 to_u16(in f64 x) { return (u16)x; }
[[noinline]] static f32 from_i32(in i32 x) { return (f32)x; }
[[noinline]] static f32 from_u32(in u32 x) { return (f32)x; }
[[noinline]] static f64 from_i64(in i64 x) { return (f64)x; }
[[noinline]] static f64 from_u64(in u64 x) { return (f64)x; }
[[noinline]] static f32 u64_to_f32(in u64 x) { return (f32)x; }
[[noinline]] static f64 from_i8(in i8 x) { return (f64)x; }
[[noinline]] static f32 from_u8(in u8 x) { return (f32)x; }
[[noinline]] static f64 from_i16(in i16 x) { return (f64)x; }
[[noinline]] static f64 from_u16(in u16 x) { return (f64)x; }
[[noinline]] static f64 widen(in f32 x) { return x; }
[[noinline]] static f32 narrow(in f64 x) { return (f32)x; }
[[noinline]] static f64 from_bits(in u64 x) { union bits64 cell; cell.bits = x; return cell.value; }
[[noinline]] static u32 to_bits(in f32 x) { union bits32 cell; cell.value = x; return cell.bits; }

static u32 check_conversions() {
    // Toward zero, at the ends of each range.
    if (to_i32(h64(2147483647.75)) != 2147483647) return 122u32;
    if (to_i32(h64(-2147483648.75)) != -2147483647 - 1) return 123u32;
    if (to_i32(h64(-1.5)) != -1 || to_i32(h64(-0.9)) != 0 || to_i32(h64(0.9)) != 0) return 124u32;
    if (to_u32(h64(4294967295.9)) != 4294967295u32 || to_u32(h64(-0.9)) != 0u32) return 125u32;
    if (to_i64(f64_of(0x43dfffffffffffffu64)) != 9223372036854774784) return 126u32;
    if (to_i64(h64(-9223372036854775808.0)) != -9223372036854775807 - 1) return 127u32;
    if (to_u64(f64_of(0x43efffffffffffffu64)) != 18446744073709549568u64) return 128u32;
    if (f32_to_i32(f32_of(0x4effffffu32)) != 2147483520) return 129u32;
    if (f32_to_u64(f32_of(0x5f7fffffu32)) != 18446742974197923840u64) return 130u32;
    if (to_i8(h64(-128.9)) != -128 || to_i8(h64(127.9)) != 127) return 131u32;
    if (to_u8(h32(255.9f32)) != 255u8) return 132u32;
    if (to_i16(h64(-32768.5)) != -32768 || to_u16(h64(65535.5)) != 65535u16) return 133u32;
    // Rounded to nearest, ties to even.
    if (bits32_of(from_i32(hs(16777217))) != 0x4b800000u32) return 134u32;
    if (bits32_of(from_i32(hs(-16777219))) != 0xcb800002u32) return 135u32;
    if (bits32_of(from_u32(hu(4294967295u64))) != 0x4f800000u32) return 136u32;
    if (bits64_of(from_i64(hs(9007199254740993))) != 0x4340000000000000u64) return 137u32;
    if (bits64_of(from_i64(hs(-9223372036854775807 - 1))) != 0xc3e0000000000000u64) return 138u32;
    if (bits64_of(from_u64(hu(18446744073709551615u64))) != 0x43f0000000000000u64) return 139u32;
    if (bits32_of(u64_to_f32(hu(18446744073709551615u64))) != 0x5f800000u32) return 140u32;
    if (from_i8(hs(-128)) != -128.0 || from_u8(hu(255u64)) != 255.0f32) return 141u32;
    if (from_i16(hs(-32768)) != -32768.0 || from_u16(hu(65535u64)) != 65535.0) return 142u32;
    // Between f32 and f64: NaN payloads, overflow, and ties to even.
    if (bits64_of(widen(f32_of(0x3dcccccdu32))) != 0x3fb99999a0000000u64) return 143u32;
    if (bits64_of(widen(f32_of(0x7fc12345u32))) != 0x7ff82468a0000000u64) return 144u32;
    if (bits64_of(widen(f32_of(0x7f812345u32))) != 0x7ff82468a0000000u64) return 145u32;
    if (bits32_of(narrow(h64(0.1))) != 0x3dcccccdu32) return 146u32;
    if (bits32_of(narrow(h64(1e300))) != 0x7f800000u32) return 147u32;
    if (bits32_of(narrow(f64_of(0x7ff8123400000000u64))) != 0x7fc091a0u32) return 148u32;
    if (bits32_of(narrow(f64_of(0xfff4567800000000u64))) != 0xffe2b3c0u32) return 149u32;
    if (bits32_of(narrow(f64_of(0x3ff0000010000000u64))) != 0x3f800000u32) return 150u32;
    if (bits32_of(narrow(f64_of(0x3ff0000030000000u64))) != 0x3f800002u32) return 151u32;
    // Bits between general and floating registers.
    if (bits64_of(from_bits(hu(0xfff0000000005678u64))) != 0xfff0000000005678u64) return 152u32;
    if (to_bits(f32_of(0x7f800001u32)) != 0x7f800001u32) return 153u32;
    return 0u32;
}

// Constants: fmov immediates, +0.0 and -0.0, and others through general
// registers.
[[noinline]] static f64 constant64(in u32 which) {
    switch (which) {
    case 0u32: return 2.0;
    case 1u32: return -31.0;
    case 2u32: return 0.125;
    case 3u32: return 0.0;
    case 4u32: return -0.0;
    case 5u32: return 0.1;
    case 6u32: return 1e300;
    case 7u32: return 1.0 / 0.0;
    default: return 3.141592653589793;
    }
}

[[noinline]] static f32 constant32(in u32 which) {
    switch (which) {
    case 0u32: return -2.5f32;
    case 1u32: return 0.0f32;
    case 2u32: return -0.0f32;
    case 3u32: return 0.1f32;
    default: return 16777216.0f32;
    }
}

volatile u64 constants64[9] = {
    0x4000000000000000u64, 0xc03f000000000000u64, 0x3fc0000000000000u64, 0x0000000000000000u64,
    0x8000000000000000u64, 0x3fb999999999999au64, 0x7e37e43c8800759cu64, 0x7ff0000000000000u64,
    0x400921fb54442d18u64,
};
volatile u32 constants32[5] = {0xc0200000u32, 0x00000000u32, 0x80000000u32, 0x3dcccccdu32,
                               0x4b800000u32};

static u32 check_constants() {
    for (u32 i = 0u32; i < 9u32; ++i) {
        if (bits64_of(constant64((u32)hu(i))) != constants64[i]) return 154u32 + i;
    }
    for (u32 i = 0u32; i < 5u32; ++i) {
        if (bits32_of(constant32((u32)hu(i))) != constants32[i]) return 163u32 + i;
    }
    return 0u32;
}

struct mixed {
    u8 tag;
    f32 single;
    f64 double;
};

f64 global_scale = 1.5;
f32 global_table[4] = {1.0f32, 2.0f32, 4.0f32, 8.0f32};
volatile f64 volatile_cell = 0.0;

[[noinline]] static f64 sum(in const f64 *values, in u32 count) {
    f64 total = 0.0;
    for (u32 i = 0u32; i < count; ++i) total = total + values[i];
    return total;
}

[[noinline]] static void scale(in f32 *values, in uptr count, in f32 factor) {
    for (uptr i = 0; i < count; ++i) values[i] = values[i] * factor;
}

[[noinline]] static f64 member_sum(in const struct mixed *items, in u32 count) {
    f64 total = 0.0;
    for (u32 i = 0u32; i < count; ++i) total = total + items[i].single + items[i].double * global_scale;
    return total;
}

static u32 check_memory() {
    f64 values[5] = {1.0, 2.0, 3.0, 4.0, 5.5};
    if (sum(values, 5u32) != 15.5) return 168u32;
    f32 singles[3] = {1.5f32, -2.0f32, 0.25f32};
    scale(singles, 3, 4.0f32);
    if (singles[0] != 6.0f32 || singles[1] != -8.0f32 || singles[2] != 1.0f32) return 169u32;
    struct mixed items[2];
    items[0].tag = 1u8;
    items[0].single = 0.5f32;
    items[0].double = 2.0;
    items[1].tag = 2u8;
    items[1].single = -1.0f32;
    items[1].double = 4.0;
    if (member_sum(items, 2u32) != 8.5) return 170u32;
    scale(global_table, 4, 0.5f32);
    if (global_table[3] != 4.0f32 || global_table[0] != 0.5f32) return 171u32;
    volatile_cell = 2.75;
    if (volatile_cell * v_one != 2.75) return 172u32;
    return 0u32;
}

// Rotations and exchanges of floating loop values: PHI copy cycles.
[[noinline]] static f64 rotate3(in u32 count) {
    f64 a = 1.0;
    f64 b = 2.0;
    f64 c = 3.0;
    for (u32 i = 0u32; i < count; ++i) {
        const f64 t = a;
        a = b;
        b = c;
        c = t;
    }
    return a * 100.0 + b * 10.0 + c;
}

[[noinline]] static f32 exchange(in u32 count, in f32 x, in f32 y) {
    f32 a = x;
    f32 b = y;
    u32 i = 0u32;
    while (i < count) {
        const f32 t = a;
        a = b + 1.0f32;
        b = t;
        i = i + 1u32;
    }
    return a * 10.0f32 + b;
}

// Fibonacci in floating values: a recurrence through two PHIs.
[[noinline]] static f64 fibonacci(in u32 count) {
    f64 a = 0.0;
    f64 b = 1.0;
    for (u32 i = 0u32; i < count; ++i) {
        const f64 next = a + b;
        a = b;
        b = next;
    }
    return a;
}

// More live values than registers.
[[noinline]] static f64 pressure(in f64 seed) {
    f64 v0 = seed + 1.0;   f64 v1 = seed * 2.0;  f64 v2 = seed + 3.0;  f64 v3 = seed * 4.0;
    f64 v4 = seed + 5.0;   f64 v5 = seed * 6.0;  f64 v6 = seed + 7.0;  f64 v7 = seed * 8.0;
    f64 v8 = seed + 9.0;   f64 v9 = seed * 10.0; f64 v10 = seed + 11.0; f64 v11 = seed * 12.0;
    f64 v12 = seed + 13.0; f64 v13 = seed * 14.0; f64 v14 = seed + 15.0; f64 v15 = seed * 16.0;
    f64 v16 = seed + 17.0; f64 v17 = seed * 18.0; f64 v18 = seed + 19.0; f64 v19 = seed * 20.0;
    f64 v20 = seed + 21.0; f64 v21 = seed * 22.0; f64 v22 = seed + 23.0; f64 v23 = seed * 24.0;
    f64 v24 = seed + 25.0; f64 v25 = seed * 26.0; f64 v26 = seed + 27.0; f64 v27 = seed * 28.0;
    f64 v28 = seed + 29.0; f64 v29 = seed * 30.0; f64 v30 = seed + 31.0; f64 v31 = seed * 32.0;
    f64 v32 = seed + 33.0; f64 v33 = seed * 34.0; f64 v34 = seed + 35.0; f64 v35 = seed * 36.0;
    for (u32 i = 0u32; i < 3u32; ++i) {
        v0 = v0 + v35; v1 = v1 + v0; v2 = v2 + v1; v3 = v3 + v2; v4 = v4 + v3; v5 = v5 + v4;
        v6 = v6 + v5; v7 = v7 + v6; v8 = v8 + v7; v9 = v9 + v8; v10 = v10 + v9;
        v11 = v11 + v10; v12 = v12 + v11; v13 = v13 + v12; v14 = v14 + v13; v15 = v15 + v14;
        v16 = v16 + v15; v17 = v17 + v16; v18 = v18 + v17; v19 = v19 + v18; v20 = v20 + v19;
        v21 = v21 + v20; v22 = v22 + v21; v23 = v23 + v22; v24 = v24 + v23; v25 = v25 + v24;
        v26 = v26 + v25; v27 = v27 + v26; v28 = v28 + v27; v29 = v29 + v28; v30 = v30 + v29;
        v31 = v31 + v30; v32 = v32 + v31; v33 = v33 + v32; v34 = v34 + v33; v35 = v35 + v34;
    }
    return v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 +
           v15 + v16 + v17 + v18 + v19 + v20 + v21 + v22 + v23 + v24 + v25 + v26 + v27 +
           v28 + v29 + v30 + v31 + v32 + v33 + v34 + v35;
}

[[noinline]] static f64 opaque(in f64 x) { return x * v_one; }

// Values live across calls, in registers the calls preserve or in homes.
[[noinline]] static f64 across(in f64 x) {
    const f64 a = x + 1.0;
    const f64 b = x * 3.0;
    const f32 c = (f32)x - 0.5f32;
    const f64 d = opaque(a);
    const f64 e = opaque(b);
    return a + b + c + d + e;
}

static u32 check_allocation() {
    if (rotate3((u32)hu(4u64)) != 231.0 || rotate3((u32)hu(5u64)) != 312.0 ||
        rotate3((u32)hu(6u64)) != 123.0) {
        return 173u32;
    }
    if (exchange((u32)hu(3u64), h32(1.0f32), h32(2.0f32)) != 42.0f32) return 174u32;
    if (fibonacci((u32)hu(40u64)) != 102334155.0) return 175u32;
    if (pressure(v_one) != 1873128.0) return 176u32;
    if (across(h64(2.0)) != 19.5) return 177u32;
    return 0u32;
}

// Calls: more floating arguments than registers, mixed with integers,
// under both ABIs, and floating results.
[[noinline]] static f64 x_many(in f64 a1, in f64 a2, in f64 a3, in f64 a4, in f64 a5,
                               in f64 a6, in f64 a7, in f64 a8, in f64 a9, in f64 a10,
                               in f64 a11, in f64 a12, in f64 a13, in f64 a14, in f64 a15,
                               in f64 a16, in f64 a17, in f64 a18, in f64 a19, in f64 a20,
                               in f64 a21, in f64 a22, in f64 a23, in f64 a24, in f64 a25,
                               in f32 a26) {
    return a1 + a2 * 2.0 + a3 * 3.0 + a4 * 4.0 + a5 * 5.0 + a6 * 6.0 + a7 * 7.0 + a8 * 8.0 +
           a9 * 9.0 + a10 * 10.0 + a11 * 11.0 + a12 * 12.0 + a13 * 13.0 + a14 * 14.0 +
           a15 * 15.0 + a16 * 16.0 + a17 * 17.0 + a18 * 18.0 + a19 * 19.0 + a20 * 20.0 +
           a21 * 21.0 + a22 * 22.0 + a23 * 23.0 + a24 * 24.0 + a25 * 25.0 + a26 * 26.0f32;
}

[[abi("aapcs64"), noinline]]
static f64 c_many(in f64 a1, in f32 a2, in u32 i1, in f64 a3, in f64 a4, in f64 a5, in f64 a6,
                  in i64 i2, in f64 a7, in f64 a8, in f32 a9, in f64 a10) {
    return a1 + a2 * 2.0f32 + (f64)i1 * 100.0 + a3 * 3.0 + a4 * 4.0 + a5 * 5.0 + a6 * 6.0 +
           (f64)i2 * 1000.0 + a7 * 7.0 + a8 * 8.0 + a9 * 9.0f32 + a10 * 10.0;
}

[[abi("aapcs64"), noinline]] static f32 c_square(in f32 x) { return x * x; }

typedef f64 (*binary64)(in f64 x, in f64 y);

[[noinline]] static f64 apply(in binary64 f, in f64 x, in f64 y) { return f(x, y); }

[[noinline]] static f64 recursive_sum(in u32 depth, in f64 value) {
    if (depth == 0u32) return value;
    return value + recursive_sum(depth - 1u32, value * 0.5);
}

// Records of floating members: homogeneous aggregates in SIMD and
// floating-point registers, and mixed records.
struct vec3 {
    f32 x;
    f32 y;
    f32 z;
};

struct pair64 {
    f64 a;
    f64 b;
};

struct five {
    f64 values[5];
};

struct tagged {
    f64 value;
    i64 tag;
};

// Under x, a and b share one 64-bit piece in a SIMD and floating-point
// register, and n takes a general one.
struct packed2 {
    f32 a;
    f32 b;
    u32 n;
};

[[noinline]] static struct vec3 x_cross3(in struct vec3 u, in struct vec3 v) {
    struct vec3 r;
    r.x = u.y * v.z - u.z * v.y;
    r.y = u.z * v.x - u.x * v.z;
    r.z = u.x * v.y - u.y * v.x;
    return r;
}

[[abi("aapcs64"), noinline]] static struct vec3 c_scale3(in struct vec3 u, in f32 factor) {
    struct vec3 r;
    r.x = u.x * factor;
    r.y = u.y * factor;
    r.z = u.z * factor;
    return r;
}

[[noinline]] static struct pair64 x_swap(in struct pair64 p) {
    struct pair64 q;
    q.a = p.b;
    q.b = p.a;
    return q;
}

[[abi("aapcs64"), noinline]] static struct pair64 c_halve(in struct pair64 p) {
    struct pair64 q;
    q.a = p.a * 0.5;
    q.b = p.b * 0.5;
    return q;
}

[[noinline]] static struct five x_reverse(in struct five f) {
    struct five r;
    for (u32 i = 0u32; i < 5u32; ++i) r.values[i] = f.values[4u32 - i];
    return r;
}

[[abi("aapcs64"), noinline]] static f64 c_total(in struct five f) {
    return f.values[0] + f.values[1] + f.values[2] + f.values[3] + f.values[4];
}

[[noinline]] static struct tagged x_retag(in struct tagged t) {
    struct tagged r;
    r.value = t.value * 2.0;
    r.tag = t.tag + 1;
    return r;
}

[[noinline]] static struct packed2 x_shuffle(in struct packed2 p) {
    struct packed2 r;
    r.a = p.b * 2.0f32;
    r.b = p.a + (f32)p.n;
    r.n = p.n + 1u32;
    return r;
}

[[noinline]] static f32 x_spread(in struct packed2 p) { return p.b - p.a; }

[[abi("aapcs64"), noinline]] static struct tagged c_retag(in struct tagged t) {
    struct tagged r;
    r.value = t.value + 0.25;
    r.tag = t.tag * 2;
    return r;
}

static u32 check_calls() {
    const f64 one = h64(1.0);
    const f64 many = x_many(one, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0, 9.0, 10.0, 11.0, 12.0, 13.0,
                            14.0, 15.0, 16.0, 17.0, 18.0, 19.0, 20.0, 21.0, 22.0, 23.0, 24.0,
                            25.0, h32(26.0f32));
    if (many != 6201.0) return 178u32;
    const f64 c = c_many(one, h32(2.0f32), 3u32, 4.0, 5.0, 6.0, 7.0, hs(-2), 8.0, 9.0,
                         h32(10.0f32), h64(11.0));
    if (c != -1263.0) return 179u32;
    if (c_square(h32(-1.5f32)) != 2.25f32) return 180u32;
    if (apply(div64, one, h64(8.0)) != 0.125) return 181u32;
    if (recursive_sum((u32)hu(3u64), h64(8.0)) != 15.0) return 182u32;
    struct vec3 u;
    u.x = h32(1.0f32);
    u.y = 2.0f32;
    u.z = 3.0f32;
    struct vec3 v;
    v.x = 4.0f32;
    v.y = 5.0f32;
    v.z = 6.0f32;
    const struct vec3 w = x_cross3(u, v);
    if (w.x != -3.0f32 || w.y != 6.0f32 || w.z != -3.0f32) return 183u32;
    const struct vec3 s = c_scale3(w, -2.0f32);
    if (s.x != 6.0f32 || s.y != -12.0f32 || s.z != 6.0f32) return 184u32;
    struct pair64 p;
    p.a = h64(1.25);
    p.b = -7.5;
    const struct pair64 q = c_halve(x_swap(p));
    if (q.a != -3.75 || q.b != 0.625) return 185u32;
    struct five f;
    for (u32 i = 0u32; i < 5u32; ++i) f.values[i] = (f64)hu(i) + 0.5;
    const struct five r = x_reverse(f);
    if (r.values[0] != 4.5 || r.values[4] != 0.5) return 186u32;
    if (c_total(r) != 12.5) return 187u32;
    struct tagged t;
    t.value = h64(3.0);
    t.tag = 40;
    const struct tagged t2 = c_retag(x_retag(t));
    if (t2.value != 6.25 || t2.tag != 82) return 188u32;
    struct packed2 p2;
    p2.a = h32(1.5f32);
    p2.b = -4.0f32;
    p2.n = 3u32;
    const struct packed2 s2 = x_shuffle(p2);
    if (s2.a != -8.0f32 || s2.b != 4.5f32 || s2.n != 4u32) return 189u32;
    if (x_spread(s2) != 12.5f32) return 190u32;
    return 0u32;
}

global u32 test_main() {
    u32 failure = check_arithmetic();
    if (failure == 0u32) failure = check_comparisons();
    if (failure == 0u32) failure = check_conversions();
    if (failure == 0u32) failure = check_constants();
    if (failure == 0u32) failure = check_memory();
    if (failure == 0u32) failure = check_allocation();
    if (failure == 0u32) failure = check_calls();
    return failure;
}
