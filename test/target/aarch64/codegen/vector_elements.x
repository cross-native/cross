// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Advanced SIMD forms of single lanes and constants, with runtime inputs:
// floating products by a splat or a lane (by element), also added and
// subtracted, stores of each lane of each element width, loads of one
// element into every lane, and, or, exclusive or, minimum, and maximum of
// every lane, and constant vectors of different lanes. Each expected value was computed
// independently of Cross. test_main returns 0, or the number of the failed
// check.

typedef u8 u8x16 [[vector_size(16)]];
typedef i8 i8x16 [[vector_size(16)]];
typedef u16 u16x8 [[vector_size(16)]];
typedef i16 i16x8 [[vector_size(16)]];
typedef i16 i16x4 [[vector_size(8)]];
typedef i32 i32x4 [[vector_size(16)]];
typedef i32 i32x2 [[vector_size(8)]];
typedef u32 u32x4 [[vector_size(16)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef u64 u64x2 [[vector_size(16)]];
typedef f32 f32x4 [[vector_size(16)]];
typedef f32 f32x2 [[vector_size(8)]];
typedef f64 f64x2 [[vector_size(16)]];

union f32_view { f32 value; u32 bits; };
union f64_view { f64 value; u64 bits; };
static u32 f32_bits(in f32 value) { union f32_view view; view.value = value; return view.bits; }
static u64 f64_bits(in f64 value) { union f64_view view; view.value = value; return view.bits; }

volatile f32 v_f32[4] = {1.5f32, -2.0f32, 0.25f32, 3.0f32};
volatile f64 v_f64[2] = {1.5f64, -0.5f64};
volatile u32 v_u32[4] = {0x0f0f1234u32, 0xff00ff00u32, 0x12345678u32, 0x80000001u32};
volatile u64 v_u64[2] = {0x0123456789abcdefu64, 0xfedcba9876543210u64};
volatile u8 v_u8[16] = {1u8, 2u8, 4u8, 8u8, 16u8, 32u8, 64u8, 128u8, 3u8, 5u8, 7u8, 9u8, 11u8, 13u8, 0x81u8, 0xffu8};
volatile u16 v_u16[8] = {0x0101u16, 0x0202u16, 0x0404u16, 0x0808u16, 0x1010u16, 0x2020u16, 0x4040u16, 0x8080u16};

[[noinline]] static f32x4 f32x4_of(in u32 skew) {
    f32x4 v = (f32x4)0.0f32;
    for (u32 k = 0u32; k < 4u32; ++k) v[k] = v_f32[(k + skew) & 3u32];
    return v;
}

[[noinline]] static f64x2 f64x2_of() {
    f64x2 v = (f64x2)0.0f64;
    v[0] = v_f64[0];
    v[1] = v_f64[1];
    return v;
}

[[noinline]] static u32x4 u32x4_of() {
    u32x4 v = (u32x4)0u32;
    for (u32 k = 0u32; k < 4u32; ++k) v[k] = v_u32[k];
    return v;
}

[[noinline]] static u8x16 u8x16_of() {
    u8x16 v = (u8x16)0u8;
    for (u32 k = 0u32; k < 16u32; ++k) v[k] = v_u8[k];
    return v;
}

[[noinline]] static u16x8 u16x8_of() {
    u16x8 v = (u16x8)0u16;
    for (u32 k = 0u32; k < 8u32; ++k) v[k] = v_u16[k];
    return v;
}

// By element: a splat of a scalar, and of a lane.
[[noinline]] static f32x4 scale(in f32x4 v, in f32 x) { return v * (f32x4)x; }
[[noinline]] static f32x2 scale2(in f32x2 v, in f32 x) { return (f32x2)x * v; }
[[noinline]] static f64x2 scale_double(in f64x2 v, in f64 x) { return v * (f64x2)x; }
[[noinline]] static f32x4 scale_lane(in f32x4 v, in f32x4 w) { return v * (f32x4)w[2]; }
[[noinline]] static f32x4 accumulate(in f32x4 a, in f32x4 v, in f32 x) { return a + v * (f32x4)x; }
[[noinline]] static f32x4 deduct(in f32x4 a, in f32x4 v, in f32x4 w) { return a - v * (f32x4)w[3]; }
[[noinline]] static f64x2 accumulate_double(in f64x2 a, in f64x2 v, in f64 x) { return a + (f64x2)x * v; }

// Each matrix column times one element of a vector, as a transform does.
[[noinline]] static void transform(in f32 *result, in const f32x4 *columns, in const f32 *v) {
    const f32x4 r = columns[0] * (f32x4)v[0] + columns[1] * (f32x4)v[1] + columns[2] * (f32x4)v[2] +
                    columns[3] * (f32x4)v[3];
    result[0] = r[0];
    result[1] = r[1];
    result[2] = r[2];
}

// Stores of lanes: at a base register, at an offset, and lane 0.
[[noinline]] static void store_f32(in f32 *p, in f32x4 v, in u32 lane) {
    if (lane == 0u32) *p = v[0];
    if (lane == 1u32) *p = v[1];
    if (lane == 2u32) *p = v[2];
    if (lane == 3u32) *p = v[3];
}
[[noinline]] static void store_u8(in u8 *p, in u8x16 v) {
    p[0] = v[15];
    p[1] = v[0];
    p[2] = v[7];
}
[[noinline]] static void store_u16(in u16 *p, in u16x8 v) { *p = v[5]; }
[[noinline]] static void store_u64(in u64 *p, in u64x2 v) {
    p[0] = v[1];
    p[1] = v[0];
}
[[noinline]] static void store_f64(in f64 *p, in f64x2 v) { *p = v[1]; }

// Loads of one element into every lane.
[[noinline]] static f32x4 replicate_f32(in const f32 *p) { return (f32x4)*p; }
[[noinline]] static u32x2 replicate_u32(in const u32 *p) { return (u32x2)*p; }
[[noinline]] static u64x2 replicate_u64(in const u64 *p) { return (u64x2)*p; }
[[noinline]] static u8x16 replicate_u8(in const u8 *p) { return (u8x16)*p; }
[[noinline]] static u16x8 replicate_u16(in const u16 *p) { return (u16x8)*p; }

// And, or, and exclusive or of every lane.
[[noinline]] static u32 xor_u32(in u32x4 v) { return v[0] ^ v[1] ^ v[2] ^ v[3]; }
[[noinline]] static u32 and_u32(in u32x4 v) { return v[0] & v[1] & v[2] & v[3]; }
[[noinline]] static u32 or_u32(in u32x4 v, in u32 x) { return x | v[0] | v[1] | v[2] | v[3]; }
[[noinline]] static u32 xor_u32x2(in u32x2 v) { return v[0] ^ v[1]; }
[[noinline]] static u64 xor_u64(in u64x2 v) { return v[0] ^ v[1]; }
[[noinline]] static u8 or_u8(in u8x16 v) {
    return v[0] | v[1] | v[2] | v[3] | v[4] | v[5] | v[6] | v[7] | v[8] | v[9] | v[10] | v[11] | v[12] | v[13] |
           v[14] | v[15];
}
[[noinline]] static u16 xor_u16(in u16x8 v) { return v[0] ^ v[1] ^ v[2] ^ v[3] ^ v[4] ^ v[5] ^ v[6] ^ v[7]; }

// Minima and maxima of every lane: running choices and trees of them.
[[noinline]] static u32 min_u32(in u32x4 v) {
    const u32 a = v[0] < v[1] ? v[0] : v[1];
    const u32 b = v[2] < v[3] ? v[2] : v[3];
    return a < b ? a : b;
}
[[noinline]] static i32 max_i32(in i32x4 v) {
    i32 m = v[0];
    m = v[1] > m ? v[1] : m;
    m = v[2] > m ? v[2] : m;
    m = v[3] > m ? v[3] : m;
    return m;
}
[[noinline]] static i32 min_i32x2(in i32x2 v) { return v[0] <= v[1] ? v[0] : v[1]; }
[[noinline]] static u32 max_u32x2(in u32x2 v) { return v[1] >= v[0] ? v[1] : v[0]; }
[[noinline]] static i16 max_i16(in i16x8 v) {
    i16 m = v[0];
    for (u32 k = 1u32; k < 8u32; ++k) m = v[k] > m ? v[k] : m;
    return m;
}
[[noinline]] static i32 min_i16x4(in i16x4 v) {
    const i16 a = v[0] < v[1] ? v[0] : v[1];
    const i16 b = v[2] < v[3] ? v[2] : v[3];
    return (i32)(a < b ? a : b);
}
[[noinline]] static u16 min_u16(in u16x8 v) {
    u16 m = v[0];
    for (u32 k = 1u32; k < 8u32; ++k) m = v[k] < m ? v[k] : m;
    return m;
}
[[noinline]] static i8 min_i8(in i8x16 v) {
    i8 m = v[0];
    for (u32 k = 1u32; k < 16u32; ++k) m = v[k] < m ? v[k] : m;
    return m;
}
[[noinline]] static u8 max_u8(in u8x16 v) {
    u8 m = v[0];
    for (u32 k = 1u32; k < 16u32; ++k) m = v[k] > m ? v[k] : m;
    return m;
}

// Vectors of constant lanes.
[[noinline]] static u32x4 ramp() {
    u32x4 v = (u32x4)0u32;
    v[1] = 0x11111111u32;
    v[2] = 0x2222u32;
    v[3] = 0x33333333u32;
    return v;
}
[[noinline]] static f32x4 weights() {
    f32x4 v = (f32x4)0.9950042f32;
    v[1] = -0.0998334f32;
    v[2] = 0.0f32;
    return v;
}
[[noinline]] static u64x2 wide_constant() { return (u64x2)0x0123456789abcdefu64; }

global i32 test_main() {
    const f32x4 a = f32x4_of(0u32);
    const f32x4 b = f32x4_of(1u32);
    const f32 x = v_f32[3];
    f32x4 r = scale(a, x);
    if (f32_bits(r[0]) != f32_bits(4.5f32) || f32_bits(r[1]) != f32_bits(-6.0f32) ||
        f32_bits(r[3]) != f32_bits(9.0f32))
        return 1;
    f32x2 half = (f32x2)0.0f32;
    half[0] = a[0];
    half[1] = a[2];
    half = scale2(half, v_f32[1]);
    if (f32_bits(half[0]) != f32_bits(-3.0f32) || f32_bits(half[1]) != f32_bits(-0.5f32)) return 2;
    const f64x2 d = f64x2_of();
    const f64x2 dr = scale_double(d, v_f64[1]);
    if (f64_bits(dr[0]) != f64_bits(-0.75f64) || f64_bits(dr[1]) != f64_bits(0.25f64)) return 3;
    r = scale_lane(a, b);
    if (f32_bits(r[0]) != f32_bits(4.5f32) || f32_bits(r[2]) != f32_bits(0.75f32)) return 4;
    r = accumulate(b, a, v_f32[2]);
    if (f32_bits(r[0]) != f32_bits(-2.0f32 + 0.375f32) || f32_bits(r[3]) != f32_bits(1.5f32 + 0.75f32)) return 5;
    r = deduct(b, a, b);
    if (f32_bits(r[0]) != f32_bits(-2.0f32 - 2.25f32) || f32_bits(r[1]) != f32_bits(0.25f32 + 3.0f32)) return 6;
    const f64x2 da = accumulate_double(d, d, v_f64[0]);
    if (f64_bits(da[0]) != f64_bits(3.75f64) || f64_bits(da[1]) != f64_bits(-1.25f64)) return 7;
    f32x4 columns[4];
    for (u32 k = 0u32; k < 4u32; ++k) columns[k] = f32x4_of(k);
    f32 vertex[4] = {1.0f32, 2.0f32, -1.0f32, 0.5f32};
    f32 moved[3] = {0.0f32, 0.0f32, 0.0f32};
    transform(&moved[0], &columns[0], &vertex[0]);
    // Lane k of column c is v_f32[(k + c) & 3].
    if (f32_bits(moved[0]) != f32_bits(((1.5f32 * 1.0f32 + -2.0f32 * 2.0f32) + 0.25f32 * -1.0f32) + 3.0f32 * 0.5f32) ||
        f32_bits(moved[1]) != f32_bits(((-2.0f32 * 1.0f32 + 0.25f32 * 2.0f32) + 3.0f32 * -1.0f32) + 1.5f32 * 0.5f32) ||
        f32_bits(moved[2]) != f32_bits(((0.25f32 * 1.0f32 + 3.0f32 * 2.0f32) + 1.5f32 * -1.0f32) + -2.0f32 * 0.5f32))
        return 8;

    f32 cell = 0.0f32;
    for (u32 lane = 0u32; lane < 4u32; ++lane) {
        store_f32(&cell, a, lane);
        if (f32_bits(cell) != f32_bits(v_f32[lane])) return 9;
    }
    u8 bytes[3] = {0u8, 0u8, 0u8};
    store_u8(&bytes[0], u8x16_of());
    if (bytes[0] != 0xffu8 || bytes[1] != 1u8 || bytes[2] != 128u8) return 10;
    u16 halfword = 0u16;
    store_u16(&halfword, u16x8_of());
    if (halfword != 0x2020u16) return 11;
    u64x2 wide = (u64x2)0u64;
    wide[0] = v_u64[0];
    wide[1] = v_u64[1];
    u64 doubles[2] = {0u64, 0u64};
    store_u64(&doubles[0], wide);
    if (doubles[0] != 0xfedcba9876543210u64 || doubles[1] != 0x0123456789abcdefu64) return 12;
    f64 single = 0.0f64;
    store_f64(&single, d);
    if (f64_bits(single) != f64_bits(-0.5f64)) return 13;

    const f32 source = v_f32[2];
    r = replicate_f32(&source);
    if (f32_bits(r[0]) != f32_bits(0.25f32) || f32_bits(r[3]) != f32_bits(0.25f32)) return 14;
    const u32 word = v_u32[1];
    const u32x2 words = replicate_u32(&word);
    if (words[0] != 0xff00ff00u32 || words[1] != 0xff00ff00u32) return 15;
    const u64 doubleword = v_u64[1];
    if (replicate_u64(&doubleword)[1] != 0xfedcba9876543210u64) return 16;
    const u8 byte = v_u8[14];
    if (replicate_u8(&byte)[11] != 0x81u8) return 17;
    const u16 short_value = v_u16[3];
    if (replicate_u16(&short_value)[6] != 0x0808u16) return 18;

    const u32x4 w = u32x4_of();
    if (xor_u32(w) != (0x0f0f1234u32 ^ 0xff00ff00u32 ^ 0x12345678u32 ^ 0x80000001u32)) return 19;
    if (and_u32(w) != (0x0f0f1234u32 & 0xff00ff00u32 & 0x12345678u32 & 0x80000001u32)) return 20;
    if (or_u32(w, 0x40u32) != (0x40u32 | 0x0f0f1234u32 | 0xff00ff00u32 | 0x12345678u32 | 0x80000001u32))
        return 21;
    u32x2 pair = (u32x2)0u32;
    pair[0] = v_u32[0];
    pair[1] = v_u32[2];
    if (xor_u32x2(pair) != (0x0f0f1234u32 ^ 0x12345678u32)) return 22;
    if (xor_u64(wide) != (0x0123456789abcdefu64 ^ 0xfedcba9876543210u64)) return 23;
    if (or_u8(u8x16_of()) != 0xffu8) return 24;
    if (xor_u16(u16x8_of()) != 0xffffu16) return 25;

    const u32x4 constants = ramp();
    if (constants[0] != 0u32 || constants[1] != 0x11111111u32 || constants[2] != 0x2222u32 ||
        constants[3] != 0x33333333u32)
        return 26;
    const f32x4 coefficients = weights();
    if (f32_bits(coefficients[0]) != f32_bits(0.9950042f32) || f32_bits(coefficients[1]) != f32_bits(-0.0998334f32) ||
        f32_bits(coefficients[2]) != 0u32 || f32_bits(coefficients[3]) != f32_bits(0.9950042f32))
        return 27;
    if (wide_constant()[1] != 0x0123456789abcdefu64) return 28;

    if (min_u32(w) != 0x0f0f1234u32) return 29;
    i32x4 signs = (i32x4)0i32;
    for (u32 k = 0u32; k < 4u32; ++k) signs[k] = (i32)v_u32[k];
    if (max_i32(signs) != 0x12345678i32) return 30;
    i32x2 two = (i32x2)0i32;
    two[0] = (i32)v_u32[1];
    two[1] = (i32)v_u32[3];
    if (min_i32x2(two) != (i32)0x80000001u32) return 31;
    if (max_u32x2(pair) != 0x12345678u32) return 32;
    i16x8 halves = (i16x8)0i16;
    for (u32 k = 0u32; k < 8u32; ++k) halves[k] = (i16)v_u16[k];
    if (max_i16(halves) != 0x4040i16) return 33;
    i16x4 quarter = (i16x4)0i16;
    for (u32 k = 0u32; k < 4u32; ++k) quarter[k] = (i16)v_u16[k + 4u32];
    if (min_i16x4(quarter) != (i32)(i16)0x8080u16) return 34;
    if (min_u16(u16x8_of()) != 0x0101u16) return 35;
    i8x16 signed_bytes = (i8x16)0i8;
    for (u32 k = 0u32; k < 16u32; ++k) signed_bytes[k] = (i8)v_u8[k];
    if (min_i8(signed_bytes) != (i8)0x80u8) return 36;
    if (max_u8(u8x16_of()) != 0xffu8) return 37;
    return 0;
}
