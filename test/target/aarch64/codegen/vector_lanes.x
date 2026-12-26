// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Advanced SIMD lanes, constants, conversions, reductions, selects,
// memory, and calls, with runtime inputs: splats of registers and of
// constants (movi, fmov, dup), extracts and inserts of constant and
// variable lanes, widening and narrowing conversions between integer and
// floating lanes, horizontal sums and any-lane tests, selects by a scalar
// condition, vector globals, pointers, records, and arrays, vectors on the
// stack and across calls, and multiply-adds. With STRICT (-mstrict-align),
// vectors are also accessed below their alignment. test_main returns 0, or
// the number of the failed check.

typedef u8 u8x16 [[vector_size(16)]];
typedef u8 u8x8 [[vector_size(8)]];
typedef i8 i8x8 [[vector_size(8)]];
typedef u16 u16x8 [[vector_size(16)]];
typedef u16 u16x4 [[vector_size(8)]];
typedef i16 i16x8 [[vector_size(16)]];
typedef u32 u32x4 [[vector_size(16)]];
typedef i32 i32x4 [[vector_size(16)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef i32 i32x2 [[vector_size(8)]];
typedef u64 u64x2 [[vector_size(16)]];
typedef i64 i64x2 [[vector_size(16)]];
typedef f32 f32x4 [[vector_size(16)]];
typedef f32 f32x2 [[vector_size(8)]];
typedef f64 f64x2 [[vector_size(16)]];
typedef u32 loose_u32x4 [[vector_size(16), aligned(4)]];
typedef u32 bytes_u32x4 [[vector_size(16), aligned(1)]];

volatile u32 v_u32 = 0x12345678u32;
volatile u64 v_u64 = 0x0123456789abcdefu64;
volatile f32 v_f32 = 2.5f32;
volatile f64 v_f64 = -0.75f64;
volatile u8 v_u8 = 0xa5u8;
volatile uptr v_index = 2;
volatile u32 v_one = 1u32;

static u32 f32_bits(in f32 value) {
    union { f32 value; u32 bits; } view;
    view.value = value;
    return view.bits;
}
static u64 f64_bits(in f64 value) {
    union { f64 value; u64 bits; } view;
    view.value = value;
    return view.bits;
}

[[noinline]] static u32x4 count_u32x4(in u32 base) {
    u32x4 v;
    v[0] = base;
    v[1] = base + 1u32;
    v[2] = base + 2u32;
    v[3] = base + 3u32;
    return v;
}

// --- Splats ---

[[noinline]] static u32x4 splat_u32(in u32 x) { return (u32x4)x; }
[[noinline]] static u64x2 splat_u64(in u64 x) { return (u64x2)x; }
[[noinline]] static u8x16 splat_u8(in u8 x) { return (u8x16)x; }
[[noinline]] static f32x4 splat_f32(in f32 x) { return (f32x4)x; }
[[noinline]] static f64x2 splat_f64(in f64 x) { return (f64x2)x; }
[[noinline]] static u32x2 splat_u32x2(in u32 x) { return (u32x2)x; }

[[noinline]] static u32 splat_before_store(const u32 *p, u32 *q, u32 x) {
    u32 old = *p;
    *q = x;
    u32x4 sum = (u32x4)old + (u32x4)x;
    return sum[1] + sum[2] + sum[3];
}

[[noinline]] static u32x4 zeros() { return (u32x4)0u32; }
[[noinline]] static u64x2 ones() { return (u64x2)0xffffffffffffffffu64; }
[[noinline]] static u8x16 bytes() { return (u8x16)0x5au8; }
[[noinline]] static u16x8 halves() { return (u16x8)200u16; }
[[noinline]] static u32x4 words() { return (u32x4)77u32; }
[[noinline]] static u32x4 large_words() { return (u32x4)0x10001u32; }
[[noinline]] static u64x2 large_doublewords() { return (u64x2)0x8000000000000001u64; }
[[noinline]] static f32x4 halves_f32() { return (f32x4)0.5f32; }
[[noinline]] static f32x4 thirds_f32() { return (f32x4)0.33f32; }
[[noinline]] static f64x2 quarters_f64() { return (f64x2)-0.25f64; }
[[noinline]] static f32x2 eighths_f32x2() { return (f32x2)0.125f32; }

// --- Lanes ---

[[noinline]] static u8 lane_u8(in u8x16 v) { return v[13]; }
[[noinline]] static u16 lane_u16(in u16x8 v) { return v[5]; }
[[noinline]] static u32 lane0_u32(in u32x4 v) { return v[0]; }
[[noinline]] static u32 lane3_u32(in u32x4 v) { return v[3]; }
[[noinline]] static u64 lane1_u64(in u64x2 v) { return v[1]; }
[[noinline]] static f32 lane0_f32(in f32x4 v) { return v[0]; }
[[noinline]] static f32 lane2_f32(in f32x4 v) { return v[2]; }
[[noinline]] static f64 lane1_f64(in f64x2 v) { return v[1]; }
[[noinline]] static u32 lane_at(in u32x4 v, in uptr index) { return v[index]; }
[[noinline]] static f64 lane_at_f64(in f64x2 v, in uptr index) { return v[index]; }
[[noinline]] static u32x4 put_u32(in u32x4 v, in u32 x) {
    u32x4 r = v;
    r[2] = x;
    return r;
}
[[noinline]] static u32x4 put_zero(in u32x4 v) {
    u32x4 r = v;
    r[1] = 0u32;
    return r;
}
[[noinline]] static u8x16 put_u8(in u8x16 v, in u8 x) {
    u8x16 r = v;
    r[15] = x;
    return r;
}
[[noinline]] static u64x2 put_u64(in u64x2 v, in u64 x) {
    u64x2 r = v;
    r[0] = x;
    return r;
}
[[noinline]] static f32x4 put_f32(in f32x4 v, in f32 x) {
    f32x4 r = v;
    r[3] = x;
    return r;
}
[[noinline]] static f64x2 put_f64(in f64x2 v, in f64 x) {
    f64x2 r = v;
    r[1] = x;
    return r;
}
[[noinline]] static u32x2 put_u32x2(in u32x2 v, in u32 x) {
    u32x2 r = v;
    r[1] = x;
    return r;
}
[[noinline]] static u32x4 put_at(in u32x4 v, in uptr index, in u32 x) {
    u32x4 r = v;
    r[index] = x;
    return r;
}
[[noinline]] static f32x4 put_at_f32(in f32x4 v, in uptr index, in f32 x) {
    f32x4 r = v;
    r[index] = x;
    return r;
}
// The result shares its register with the scalar it inserts.
[[noinline]] static f32x4 put_own(in f32x4 v, in f32 x) {
    f32x4 r = v;
    r[0] = x * 2.0f32;
    return r;
}

// --- Conversions ---

[[noinline]] static u64x2 widen_u32(in u32x2 v) { u64x2 r = v; return r; }
[[noinline]] static i64x2 widen_i32(in i32x2 v) { i64x2 r = v; return r; }
[[noinline]] static u32x4 widen_u16(in u16x4 v) { u32x4 r = v; return r; }
[[noinline]] static i16x8 widen_i8(in i8x8 v) { i16x8 r = v; return r; }
[[noinline]] static u32x2 narrow_u64(in u64x2 v) { u32x2 r = v; return r; }
[[noinline]] static u16x4 narrow_u32(in u32x4 v) { u16x4 r = v; return r; }
[[noinline]] static u8x8 narrow_u16(in u16x8 v) { u8x8 r = v; return r; }
[[noinline]] static f64x2 widen_f32(in f32x2 v) { f64x2 r = v; return r; }
[[noinline]] static f32x2 narrow_f64(in f64x2 v) { f32x2 r = v; return r; }
[[noinline]] static f32x4 float_i32(in i32x4 v) { f32x4 r = v; return r; }
[[noinline]] static f32x4 float_u32(in u32x4 v) { f32x4 r = v; return r; }
[[noinline]] static f64x2 float_i64(in i64x2 v) { f64x2 r = v; return r; }
[[noinline]] static f64x2 float_u64(in u64x2 v) { f64x2 r = v; return r; }
[[noinline]] static f32x2 float_i32x2(in i32x2 v) { f32x2 r = v; return r; }
[[noinline]] static f64x2 float_wide_i32(in i32x2 v) { f64x2 r = v; return r; }
[[noinline]] static f64x2 float_wide_u32(in u32x2 v) { f64x2 r = v; return r; }
[[noinline]] static i32x4 integer_f32(in f32x4 v) { i32x4 r = v; return r; }
[[noinline]] static u32x4 unsigned_f32(in f32x4 v) { u32x4 r = v; return r; }
[[noinline]] static i64x2 integer_f64(in f64x2 v) { i64x2 r = v; return r; }
[[noinline]] static u64x2 unsigned_f64(in f64x2 v) { u64x2 r = v; return r; }
[[noinline]] static i32x2 integer_narrow_f64(in f64x2 v) { i32x2 r = v; return r; }
[[noinline]] static i64x2 integer_wide_f32(in f32x2 v) { i64x2 r = v; return r; }
[[noinline]] static u64 bits_of_u32x2(in u32x2 v) {
    union { u32x2 lanes; u64 bits; } view;
    view.lanes = v;
    return view.bits;
}
[[noinline]] static u32x2 u32x2_of_bits(in u64 bits) {
    union { u32x2 lanes; u64 bits; } view;
    view.bits = bits;
    return view.lanes;
}

// --- Reductions ---

[[noinline]] static u32 sum_u32(in u32x4 v) { return v[0] + v[1] + v[2] + v[3]; }
[[noinline]] static u32 sum_u32_from(in u32 start, in u32x4 v) {
    return start + v[0] + v[1] + v[2] + v[3];
}
[[noinline]] static u64 sum_u64(in u64x2 v) { return v[1] + v[0]; }
[[noinline]] static u32 sum_u32x2(in u32x2 v) { return v[0] + v[1]; }
[[noinline]] static f32 sum_f32(in f32x4 v) { return v[0] + v[1] + v[2] + v[3]; }
[[noinline]] static f64 sum_f64(in f64 start, in f64x2 v) { return start + v[0] + v[1]; }
[[noinline]] static bool none_equal(in u32x4 a, in u32x4 b) {
    const i32x4 m = a == b;
    return !(m[0] | m[1] | m[2] | m[3]);
}
[[noinline]] static u32 first_equal(in u32x4 a, in u32x4 b) {
    const i32x4 m = a == b;
    if (!(m[0] | m[1] | m[2] | m[3])) return 9u32;
    return 1u32;
}

// --- Selects, multiply-adds, and absolute values ---

[[noinline]] static u32x4 choose(in u32 c, in u32x4 a, in u32x4 b) { return c != 0u32 ? a : b; }
[[noinline]] static f64x2 choose_f64(in u32 c, in f64x2 a, in f64x2 b) { return c > 1u32 ? a : b; }
[[noinline]] static f32x4 multiply_add(in f32x4 a, in f32x4 b, in f32x4 c) { return a * b + c; }
[[noinline]] static f64x2 multiply_subtract(in f64x2 a, in f64x2 b, in f64x2 c) { return c - a * b; }
[[noinline]] static f32x4 multiply_add_own(in f32x4 a, in f32x4 b) { return a + a * b; }
[[noinline]] static u32x4 accumulate_u32(in u32x4 a, in u32x4 b, in u32x4 c) { return a + b * c; }
[[noinline]] static i32x2 deduct_i32(in i32x2 a, in i32x2 b, in i32x2 c) { return a - b * c; }
[[noinline]] static i32x4 any_bits(in u32x4 a, in u32x4 b) { return (a & b) != 0u32; }

// --- Memory ---

global u32x4 g_vector;
global f64x2 g_doubles[3];
struct holder {
    u8 tag;
    u32x4 lanes;
    f32x2 pair;
};
global struct holder g_holder;
global u32 g_words[12] [[aligned(16)]];
global u8 g_bytes[40] [[aligned(16)]];

[[noinline]] static u32x4 load_pointer(in const u32x4 *p) { return *p; }
[[noinline]] static void store_pointer(in u32x4 *p, in u32x4 v) { *p = v; }
[[noinline]] static f64x2 load_indexed(in const f64x2 *p, in uptr i) { return p[i]; }
[[noinline]] static void store_indexed(in f64x2 *p, in uptr i, in f64x2 v) { p[i] = v; }
[[noinline]] static u32x4 load_loose(in const loose_u32x4 *p) { return *p; }
[[noinline]] static void store_loose(in loose_u32x4 *p, in u32x4 v) { *p = v; }
[[noinline]] static u32x4 load_bytes(in const bytes_u32x4 *p) { return *p; }
[[noinline]] static void store_bytes(in bytes_u32x4 *p, in u32x4 v) { *p = v; }
[[noinline]] static u32x4 load_global() { return g_vector; }
[[noinline]] static void store_global(in u32x4 v) { g_vector = v; }
[[noinline]] static struct holder pass_holder(in struct holder h) {
    struct holder r = h;
    r.lanes = r.lanes + (u32x4)1u32;
    r.pair = r.pair * (f32x2)2.0f32;
    return r;
}

// --- Calls ---

[[noinline]] static u32x4 many(in u32x4 a, in u32x4 b, in u32x4 c, in u32x4 d, in u32x4 e,
                               in u32x4 f, in u32x4 g, in u32x4 h, in u32x4 i, in u32x4 j,
                               in u32 k, in f64x2 l) {
    return a + b + c + d + e + f + g + h + i + j * (u32x4)k + (u32x4)(u32)l[1];
}
[[abi("aapcs64"), noinline]] static u32x4 many_c(in u32x4 a, in u32x4 b, in u32x4 c, in u32x4 d,
                                                in u32x4 e, in u32x4 f, in u32x4 g, in u32x4 h,
                                                in u32x4 i, in u32x2 j, in f32 k) {
    u32x4 wide = j[0];
    wide[1] = j[1];
    return a + b + c + d + e + f + g + h + i + wide + (u32x4)(u32)k;
}
[[noinline]] static u32 touch(in u32 x) { return x * 3u32; }
// Vectors live across calls: v8-v15 keep only their low 64 bits.
[[noinline]] static u32x4 across(in u32 x) {
    const u32x4 a = count_u32x4(x);
    const u32x4 b = count_u32x4(x + 10u32);
    const f64x2 c = (f64x2)(f64)x;
    const u32 t = touch(x);
    const u32x4 d = count_u32x4(t);
    const u32 s = touch(t);
    return a + b + d + (u32x4)s + (u32x4)(u32)c[1];
}
[[noinline]] static u32x4 accumulate(in const u32x4 *items, in u32 count) {
    u32x4 total = (u32x4)0u32;
    for (u32 i = 0u32; i < count; ++i) total = total + items[i] * (u32x4)(i + 1u32);
    return total;
}
// The same with a constant count: its peeled first step adds a product
// to zero.
[[noinline]] static u32x4 accumulate_five(in const u32x4 *items) {
    u32x4 total = (u32x4)0u32;
    for (u32 i = 0u32; i < 5u32; ++i) total = total + items[i] * (u32x4)(i + 1u32);
    return total;
}

[[noinline]] static i32 narrowed_min(i32x4 x) {
    i32 lo = x[0] < x[1] ? x[0] : x[1];
    i32 hi = x[2] < x[3] ? x[2] : x[3];
    i32 left = (i8)lo;
    i32 right = (i8)hi;
    return left < right ? left : right;
}

global i32 test_main() {
    const u32 x = v_u32;
    const u64 y = v_u64;
    const f32 xf = v_f32;
    const f64 yf = v_f64;
    const u8 xb = v_u8;
    const uptr at = v_index;
    // Splats.
    if (splat_u32(x)[3] != 0x12345678u32 || splat_u32(x)[0] != 0x12345678u32) return 1;
    if (splat_u64(y)[1] != 0x0123456789abcdefu64) return 2;
    if (splat_u8(xb)[14] != 0xa5u8) return 3;
    if (f32_bits(splat_f32(xf)[2]) != f32_bits(2.5f32)) return 4;
    if (f64_bits(splat_f64(yf)[1]) != f64_bits(-0.75f64)) return 5;
    if (splat_u32x2(x)[1] != 0x12345678u32) return 6;
    u32 shared = 2;
    if (splat_before_store(&shared, &shared, 3) != 15 || shared != 3) return 74;
    if (zeros()[2] != 0u32 || ones()[1] != 0xffffffffffffffffu64) return 7;
    if (bytes()[9] != 0x5au8 || halves()[7] != 200u16 || words()[1] != 77u32) return 8;
    if (large_words()[3] != 0x10001u32 || large_doublewords()[0] != 0x8000000000000001u64) return 9;
    if (halves_f32()[1] != 0.5f32 || thirds_f32()[3] != 0.33f32) return 10;
    if (quarters_f64()[1] != -0.25f64 || eighths_f32x2()[1] != 0.125f32) return 11;
    // Lanes.
    u8x16 b16 = splat_u8(xb);
    b16[13] = 0x3cu8;
    if (lane_u8(b16) != 0x3cu8) return 12;
    u16x8 h8 = halves();
    h8[5] = (u16)x;
    if (lane_u16(h8) != 0x5678u16) return 13;
    const u32x4 c4 = count_u32x4(x);
    if (lane0_u32(c4) != x || lane3_u32(c4) != x + 3u32) return 14;
    if (lane1_u64(put_u64(splat_u64(y), 5u64)) != y || put_u64(splat_u64(y), 5u64)[0] != 5u64) return 15;
    f32x4 f4 = splat_f32(xf);
    f4[2] = -1.0f32;
    if (lane0_f32(f4) != 2.5f32 || lane2_f32(f4) != -1.0f32) return 16;
    if (lane1_f64(put_f64(splat_f64(yf), 4.0f64)) != 4.0f64) return 17;
    if (lane_at(c4, at) != x + 2u32 || lane_at_f64(put_f64(splat_f64(yf), 1.0f64), at - 1) != 1.0f64)
        return 18;
    const u32x4 p = put_u32(c4, 99u32);
    if (p[2] != 99u32 || p[1] != x + 1u32 || p[3] != x + 3u32) return 19;
    const u32x4 z = put_zero(c4);
    if (z[1] != 0u32 || z[0] != x) return 20;
    const u8x16 b = put_u8(b16, 0xeeu8);
    if (b[15] != 0xeeu8 || b[13] != 0x3cu8) return 21;
    const f32x4 g = put_f32(f4, 8.0f32);
    if (g[3] != 8.0f32 || g[2] != -1.0f32) return 22;
    const u32x2 q = put_u32x2(splat_u32x2(x), 6u32);
    if (q[1] != 6u32 || q[0] != x) return 23;
    const u32x4 r = put_at(c4, at + 1, 7u32);
    if (r[3] != 7u32 || r[2] != x + 2u32) return 24;
    const f32x4 s = put_at_f32(f4, at - 2, 3.0f32);
    if (s[0] != 3.0f32 || s[2] != -1.0f32) return 25;
    const f32x4 own = put_own(f4, xf);
    if (own[0] != 5.0f32 || own[1] != 2.5f32) return 26;
    // Conversions.
    u32x2 w2 = splat_u32x2(0xfffffffeu32);
    w2[1] = 3u32;
    const u64x2 wide = widen_u32(w2);
    if (wide[0] != 0xfffffffeu64 || wide[1] != 3u64) return 27;
    i32x2 s2 = (i32x2)(-5);
    s2[1] = 6;
    const i64x2 swide = widen_i32(s2);
    if (swide[0] != -5i64 || swide[1] != 6i64) return 28;
    u16x4 h4 = (u16x4)0xffffu16;
    h4[2] = 4u16;
    if (widen_u16(h4)[0] != 0xffffu32 || widen_u16(h4)[2] != 4u32) return 29;
    i8x8 c8 = (i8x8)(i8)-3;
    c8[7] = 100i8;
    if (widen_i8(c8)[0] != -3i16 || widen_i8(c8)[7] != 100i16) return 30;
    u64x2 n64 = splat_u64(0x1122334455667788u64);
    n64[1] = 0xffffffff00000009u64;
    if (narrow_u64(n64)[0] != 0x55667788u32 || narrow_u64(n64)[1] != 9u32) return 31;
    if (narrow_u32(c4)[1] != 0x5679u16 || narrow_u16(h8)[5] != 0x78u8) return 32;
    f32x2 p2 = (f32x2)1.5f32;
    p2[1] = -0.25f32;
    if (widen_f32(p2)[0] != 1.5f64 || widen_f32(p2)[1] != -0.25f64) return 33;
    f64x2 d2 = splat_f64(yf);
    d2[1] = 3.0e40f64;
    const f32x2 nf = narrow_f64(d2);
    if (nf[0] != -0.75f32 || f32_bits(nf[1]) != 0x7f800000u32) return 34;
    i32x4 i4 = (i32x4)(-7);
    i4[3] = 1 << 24;
    if (float_i32(i4)[0] != -7.0f32 || float_i32(i4)[3] != 16777216.0f32) return 35;
    if (float_u32(splat_u32(0xffffffffu32))[1] != 4294967296.0f32) return 36;
    i64x2 l2 = (i64x2)(-3i64);
    l2[1] = 1i64 << 53;
    if (float_i64(l2)[0] != -3.0f64 || float_i64(l2)[1] != 9007199254740992.0f64) return 37;
    if (float_u64(splat_u64(0x8000000000000000u64))[0] != 9223372036854775808.0f64) return 38;
    if (float_i32x2(s2)[0] != -5.0f32 || float_i32x2(s2)[1] != 6.0f32) return 39;
    if (float_wide_i32(s2)[0] != -5.0f64 || float_wide_u32(w2)[0] != 4294967294.0f64) return 40;
    f32x4 t4 = splat_f32(-2.75f32);
    t4[1] = 3.9f32;
    if (integer_f32(t4)[0] != -2 || integer_f32(t4)[1] != 3) return 41;
    t4[0] = 4000000000.0f32;
    if (unsigned_f32(t4)[0] != 4000000000u32) return 42;
    if (integer_f64(d2)[0] != 0i64 || unsigned_f64(splat_f64(1.0e19f64))[1] != 10000000000000000000u64)
        return 43;
    f64x2 e2 = splat_f64(-123.75f64);
    e2[1] = 2.0e9f64;
    if (integer_narrow_f64(e2)[0] != -123 || integer_narrow_f64(e2)[1] != 2000000000) return 44;
    p2[0] = -1.0e10f32;
    if (integer_wide_f32(p2)[0] != -10000000000i64 || integer_wide_f32(p2)[1] != 0i64) return 45;
    if (bits_of_u32x2(w2) != 0x00000003fffffffeu64) return 46;
    if (u32x2_of_bits(y)[0] != 0x89abcdefu32 || u32x2_of_bits(y)[1] != 0x01234567u32) return 47;
    // Reductions.
    if (sum_u32(c4) != 4u32 * x + 6u32) return 48;
    if (sum_u32_from(1000u32, c4) != 4u32 * x + 1006u32) return 49;
    if (sum_u64(n64) != 0x1122334455667788u64 + 0xffffffff00000009u64) return 50;
    if (sum_u32x2(w2) != 1u32) return 51;
    f32x4 a4 = splat_f32(0.5f32);
    a4[3] = 2.0f32;
    if (sum_f32(a4) != 3.5f32) return 52;
    if (sum_f64(10.0f64, splat_f64(yf)) != 8.5f64) return 53;
    if (!none_equal(c4, splat_u32(x + 7u32)) || none_equal(c4, splat_u32(x + 3u32))) return 54;
    if (first_equal(c4, splat_u32(x + 9u32)) != 9u32 || first_equal(c4, splat_u32(x)) != 1u32) return 55;
    // Selects and multiply-adds.
    const u32 one = v_one;
    if (choose(one, c4, z)[1] != x + 1u32 || choose(one - 1u32, c4, z)[1] != 0u32) return 56;
    if (choose_f64(one, d2, e2)[1] != 2.0e9f64) return 57;
    f32x4 m4 = splat_f32(3.0f32);
    m4[1] = -2.0f32;
    const f32x4 fused = multiply_add(m4, splat_f32(xf), splat_f32(0.5f32));
    if (fused[0] != 8.0f32 || fused[1] != -4.5f32) return 58;
    const f64x2 subtracted = multiply_subtract(splat_f64(1.5f64), splat_f64(4.0f64), splat_f64(10.0f64));
    if (subtracted[1] != 4.0f64) return 59;
    const f32x4 own_fused = multiply_add_own(m4, splat_f32(0.5f32));
    if (own_fused[0] != 4.5f32 || own_fused[1] != -3.0f32) return 60;
    // Integer products that accumulate, and lanes with common bits.
    const u32x4 accumulated = accumulate_u32(c4, c4, splat_u32(3u32));
    if (accumulated[1] != 4u32 * (x + 1u32) || accumulated[3] != 4u32 * (x + 3u32)) return 71;
    i32x2 k2 = (i32x2)(-4);
    k2[1] = 9;
    const i32x2 deducted = deduct_i32(s2, k2, (i32x2)(i32)x);
    if (deducted[0] != (i32)(4u32 * 0x12345678u32 - 5u32) || deducted[1] != (i32)(6u32 - 9u32 * 0x12345678u32))
        return 72;
    const i32x4 common = any_bits(c4, splat_u32(1u32));
    if (common[0] != 0 || common[1] != -1 || common[2] != 0 || common[3] != -1) return 73;
    i32x4 candidates = (i32x4)400;
    candidates[1] = 385;
    candidates[2] = 7;
    candidates[3] = 8;
    if (narrowed_min(candidates) != -127) return 75;
    // Memory.
    store_global(c4);
    if (load_global()[3] != x + 3u32 || g_vector[1] != x + 1u32) return 61;
    store_pointer(&g_vector, z);
    if (load_pointer(&g_vector)[0] != x || load_pointer(&g_vector)[1] != 0u32) return 62;
    store_indexed(&g_doubles[0], at, d2);
    if (load_indexed(&g_doubles[0], at)[1] != 3.0e40f64 || g_doubles[2][0] != -0.75f64) return 63;
    // At the alignment of the type: the vector's, or below it.
    store_loose((loose_u32x4 *)&g_words[4], c4);
    if (g_words[7] != x + 3u32 || load_loose((const loose_u32x4 *)&g_words[4])[0] != x) return 64;
#if defined(STRICT)
    store_loose((loose_u32x4 *)&g_words[1], c4);
    if (g_words[4] != x + 3u32 || load_loose((const loose_u32x4 *)&g_words[1])[0] != x) return 64;
    store_bytes((bytes_u32x4 *)&g_bytes[3], c4);
    if (load_bytes((const bytes_u32x4 *)&g_bytes[3])[2] != x + 2u32 || g_bytes[3] != 0x78u8) return 65;
#endif
    struct holder h;
    h.tag = 7u8;
    h.lanes = c4;
    h.pair = p2;
    g_holder = pass_holder(h);
    if (g_holder.lanes[3] != x + 4u32 || g_holder.pair[1] != -0.5f32 || g_holder.tag != 7u8) return 66;
    // Calls.
    const u32x4 sum = many(c4, c4, c4, c4, c4, c4, c4, c4, c4, c4, 2u32, splat_f64(4.0f64));
    if (sum[0] != 11u32 * x + 4u32 || sum[3] != 11u32 * (x + 3u32) + 4u32) return 67;
    const u32x4 sum_c = many_c(c4, c4, c4, c4, c4, c4, c4, c4, c4, w2, 2.0f32);
    if (sum_c[1] != 9u32 * (x + 1u32) + 3u32 + 2u32 || sum_c[2] != 9u32 * (x + 2u32)) return 68;
    const u32x4 crossed = across(x);
    if (crossed[2] != x + 2u32 + x + 12u32 + 3u32 * x + 2u32 + 9u32 * x + x) return 69;
    u32x4 items[5];
    for (u32 i = 0u32; i < 5u32; ++i) items[i] = splat_u32(i);
    if (accumulate(&items[0], 5u32)[2] != 0u32 + 2u32 + 6u32 + 12u32 + 20u32) return 70;
    if (accumulate_five(&items[0])[1] != 0u32 + 2u32 + 6u32 + 12u32 + 20u32) return 71;
    return 0;
}
