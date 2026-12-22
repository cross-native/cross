// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The Advanced SIMD forms of vector_forms.cmake: vectorized reductions,
// conditional counts, unsigned bounds, and searches; selects;
// multiply-adds; straight-line floating expressions; and lanes, constants,
// conversions, and accesses of source vectors, which SCALAR_ONLY omits.

typedef u32 u32x4 [[vector_size(16)]];
typedef i32 i32x4 [[vector_size(16)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef u64 u64x2 [[vector_size(16)]];
typedef f32 f32x4 [[vector_size(16)]];
typedef f32 f32x2 [[vector_size(8)]];
typedef f64 f64x2 [[vector_size(16)]];
typedef u32 loose_u32x4 [[vector_size(16), aligned(4)]];
typedef i16 i16x8 [[vector_size(16)]];
typedef i32 i32x2 [[vector_size(8)]];

global u64 vf_sum64(in const u64 *p, in uptr n) {
    u64 s = 0u64;
    for (uptr i = 0; i < n; ++i) s = s + p[i];
    return s;
}

global u32 vf_sum32(in const u32 *p, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) s = s + p[i];
    return s;
}

global u32 vf_count(in const u32 *p, in uptr n, in u32 k) {
    u32 c = 0u32;
    for (uptr i = 0; i < n; ++i) {
        if (p[i] == k) c = c + 1u32;
    }
    return c;
}

global u64 vf_clamp(in const u64 *p, in uptr n) {
    u64 s = 0u64;
    for (uptr i = 0; i < n; ++i) {
        u64 value = p[i];
        if (value < 4611686018427387904u64) value = 4611686018427387904u64;
        if (value > 13835058055282163711u64) value = 13835058055282163711u64;
        s = s + value;
    }
    return s;
}

global u32 vf_table[256];

global uptr vf_find(in uptr n, in u32 key) {
    uptr i = 0;
    while (i < n && vf_table[i] != key) i = i + 1;
    return i;
}

global uptr vf_find_pointer(in const u32 *p, in uptr n, in u32 key) {
    uptr i = 0;
    while (i < n && p[i] != key) i = i + 1;
    return i;
}

global u32 vf_shift(in const u32 *p, in const u32 *amounts, in uptr n) {
    u32 s = 0u32;
    for (uptr i = 0; i < n; ++i) s = s + (p[i] >> (amounts[i] & 31u32));
    return s;
}

global f64 vf_dot(in const f64 *a, in const f64 *b, in uptr n) {
    f64 s = 0.0f64;
    for (uptr i = 0; i < n; ++i) s = s + a[i] * b[i];
    return s;
}

global void vf_slp(in const f32 *a, in f32 *r) {
    const f32 x0 = a[0];
    const f32 x1 = a[1];
    const f32 x2 = a[2];
    const f32 x3 = a[3];
    r[0] = ((x0 * 0.5f32 + 1.5f32) * x0 + 2.0f32) / x0;
    r[1] = ((x1 * 0.5f32 + 1.5f32) * x1 + 2.0f32) / x1;
    r[2] = ((x2 * 0.5f32 + 1.5f32) * x2 + 2.0f32) / x2;
    r[3] = ((x3 * 0.5f32 + 1.5f32) * x3 + 2.0f32) / x3;
}

#if !defined(SCALAR_ONLY)
global f32x4 vf_fma(in f32x4 a, in f32x4 b, in f32x4 c) { return a * b + c; }

typedef f32 float_block [[vector_size(32)]];
global void vf_add_blocks(in float_block *outbuf, in const float_block *a, in const float_block *b, in uptr n) {
    for (uptr i = 0; i < n; ++i) outbuf[i] = a[i] + b[i];
}
typedef f64 single_double [[vector_size(8)]];
typedef u32 single_word [[vector_size(4)]];
global single_double vf_divide_one(in single_double x, in single_double y) { return x / y; }
global u32 vf_product_one(in u32 a, in u32 b) {
    single_word x = a, y = b, z = x * y;
    return z[0];
}
global u32x4 vf_bit_select(in u32x4 b, in u32x4 a, in u32x4 m) { return ((b ^ a) & m) ^ b; }
global u32x4 vf_inverted_mask(in u32x4 a, in u32x4 b, in u32x4 m) { return a ^ (~m & (a ^ b)); }
global u32x4 vf_insert_false(in u32x4 a, in u32x4 b, in u32x4 m) { return (~m & b) ^ (m & a); }
global u32x4 vf_select(in u32x4 m, in u32x4 a, in u32x4 b) { return (a & m) | (b & ~m); }

global i32x4 vf_negative(in i32x4 a) { return a < 0; }

global i32x4 vf_zero(in u32x4 a) { return !a; }

global u32x4 vf_splat(in u32 x) { return (u32x4)x; }

global u32x4 vf_small() { return (u32x4)77u32; }

global f32x4 vf_half() { return (f32x4)0.5f32; }

global u32 vf_lane(in u32x4 v) { return v[3]; }

global u32x4 vf_insert(in u32x4 v, in u32 x) {
    u32x4 r = v;
    r[1] = x;
    return r;
}

global u64x2 vf_widen(in u32x2 v) {
    u64x2 r = v;
    return r;
}

global u32x2 vf_narrow(in u64x2 v) {
    u32x2 r = v;
    return r;
}

global f32x4 vf_float(in i32x4 v) {
    f32x4 r = v;
    return r;
}

global f64x2 vf_double(in f32x2 v) {
    f64x2 r = v;
    return r;
}

global u32 vf_total(in u32x4 v) { return v[0] + v[1] + v[2] + v[3]; }

global u32x4 vf_loose(in const loose_u32x4 *p) { return *p; }

global u32x4 vf_shifts(in u32x4 v) { return (v << 3) ^ (v >> 7); }

global i32x4 vf_bits(in u32x4 a, in u32x4 b) { return (a & b) != 0u32; }

global i32x4 vf_nonzero(in u32x4 a) { return a != 0u32; }

global u32x4 vf_accumulate(in u32x4 a, in u32x4 b, in u32x4 c) { return a + b * c; }

global u32x4 vf_deduct(in u32x4 a, in u32x4 b, in u32x4 c) { return a - b * c; }

global f32x4 vf_scale(in f32x4 v, in f32 x) { return v * (f32x4)x; }

global f32x4 vf_scale_lane(in f32x4 v, in f32x4 w) { return v * (f32x4)w[1]; }

global f64x2 vf_scale_fma(in f64x2 a, in f64x2 v, in f64 x) { return a + v * (f64x2)x; }

global void vf_store_lane(in f32 *p, in f32x4 v) { *p = v[2]; }

global void vf_store_lanes(in f32 *p, in f32x4 v) {
    p[0] = v[0];
    p[1] = v[1];
    p[2] = v[2];
}

global u32x4 vf_replicate(in const u32 *p) { return (u32x4)*p; }

global u32 vf_xor_lanes(in u32x4 v) { return v[0] ^ v[1] ^ v[2] ^ v[3]; }

global u32 vf_min_lanes(in u32x4 v) {
    const u32 a = v[0] < v[1] ? v[0] : v[1];
    const u32 b = v[2] < v[3] ? v[2] : v[3];
    return a < b ? a : b;
}

global i32 vf_max_halves(in i16x8 v) {
    i16 m = v[0];
    m = v[1] > m ? v[1] : m;
    m = v[2] > m ? v[2] : m;
    m = v[3] > m ? v[3] : m;
    m = v[4] > m ? v[4] : m;
    m = v[5] > m ? v[5] : m;
    m = v[6] > m ? v[6] : m;
    m = v[7] > m ? v[7] : m;
    return (i32)m;
}

global i32 vf_min_pair(in i32x2 v) { return v[0] < v[1] ? v[0] : v[1]; }

global u32x4 vf_constants() {
    u32x4 v = (u32x4)0u32;
    v[1] = 0x11111111u32;
    v[3] = 0x33333333u32;
    return v;
}
#endif
