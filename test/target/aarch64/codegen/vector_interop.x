// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls between Cross and C under aapcs64 with vectors, with
// vector_interop.c compiled by Clang: 64- and 128-bit vectors in v0-v7 (d
// and q views) and on the stack among scalars, results, homogeneous
// short-vector aggregates of 128- and 64-bit members, and a record with a
// vector member passed by reference. test_main returns 0, or the number of
// the failed check.

typedef u32 u32x4 [[vector_size(16)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef u16 u16x8 [[vector_size(16)]];
typedef f32 f32x4 [[vector_size(16)]];
typedef f32 f32x2 [[vector_size(8)]];
typedef f64 f64x2 [[vector_size(16)]];

struct pair4 {
    f32x4 a;
    f32x4 b;
};

struct triple2 {
    u32x2 x;
    u32x2 y;
    u32x2 z;
};

struct mixed {
    f64x2 v;
    f64 d;
};

volatile u32 v_base = 1u32;

[[abi("aapcs64")]] {
    global u32x4 c_add(in u32x4 a, in u32x4 b);
    global f32x4 c_scale(in f32x4 v, in f32 s);
    global u32x2 c_short(in u32x2 a, in u32x2 b);
    global f64x2 c_many(in f64x2 a0, in f64x2 a1, in f64x2 a2, in f64x2 a3, in f64x2 a4,
                        in f64x2 a5, in f64x2 a6, in f64x2 a7, in f64x2 a8, in f32x2 a9,
                        in f64 a10);
    global struct pair4 c_swap(in struct pair4 p, in f32 scale);
    global struct triple2 c_rotate(in struct triple2 t, in u32x2 add);
    global f64 c_mixed(in struct mixed m);
    global u16x8 c_mix(in u16x8 a, in u64 b, in u32x2 c);
    global i32 c_checks();

    global u32x4 cross_twice(in u32x4 v) { return v + v; }

    global f64x2 cross_many(in f64x2 a0, in f64x2 a1, in f64x2 a2, in f64x2 a3, in f64x2 a4,
                            in f64x2 a5, in f64x2 a6, in f64x2 a7, in f64x2 a8, in f32x2 a9,
                            in f64 a10) {
        f64x2 r = a0 + a1 * 2.0f64 + a2 * 3.0f64 + a3 * 4.0f64 + a4 * 5.0f64 + a5 * 6.0f64 +
                  a6 * 7.0f64 + a7 * 8.0f64 + a8 * 9.0f64;
        r[0] = r[0] + (f64)a9[0] * 10.0f64 + a10;
        r[1] = r[1] + (f64)a9[1] * 10.0f64;
        return r;
    }

    global struct pair4 cross_swap(in struct pair4 p, in f32 scale) {
        struct pair4 r;
        r.a = p.b * scale;
        r.b = p.a + scale;
        return r;
    }

    global struct triple2 cross_rotate(in struct triple2 t, in u32x2 add) {
        struct triple2 r;
        r.x = t.y + add;
        r.y = t.z + add;
        r.z = t.x + add;
        return r;
    }

    global u16x8 cross_mix(in u16x8 a, in u64 b, in u32x2 c) {
        u16x8 r = a;
        r[1] = (u16)b;
        r[7] = (u16)c[1];
        return r;
    }
}

global i32 test_main() {
    const u32 base = v_base;
    u32x4 v;
    for (u32 i = 0u32; i < 4u32; ++i) v[i] = base + i;
    const u32x4 sum = c_add(v, v);
    if (sum[0] != 3u32 || sum[3] != 12u32) return 1;
    f32x4 f = (f32x4)(f32)base;
    f[2] = 2.5f32;
    const f32x4 scaled = c_scale(f, 4.0f32);
    if (scaled[0] != 4.0f32 || scaled[2] != 10.0f32) return 2;
    u32x2 w = (u32x2)(base + 9u32);
    w[1] = base;
    const u32x2 difference = c_short(w, (u32x2)base);
    if (difference[0] != 9u32 || difference[1] != 0u32) return 3;
    const f64x2 one = (f64x2)(f64)base;
    f32x2 small = (f32x2)0.5f32;
    small[1] = 0.25f32;
    const f64x2 many = c_many(one, one, one, one, one, one, one, one, one, small, 3.0f64);
    if (many[0] != 53.0f64 || many[1] != 47.5f64) return 4;
    struct pair4 p;
    p.a = f;
    p.b = scaled;
    const struct pair4 swapped = c_swap(p, 2.0f32);
    if (swapped.a[0] != 8.0f32 || swapped.a[2] != 20.0f32 || swapped.b[2] != 4.5f32) return 5;
    struct triple2 t;
    t.x = w;
    t.y = difference;
    t.z = (u32x2)7u32;
    const struct triple2 rotated = c_rotate(t, (u32x2)100u32);
    if (rotated.x[0] != 109u32 || rotated.y[1] != 107u32 || rotated.z[0] != 110u32) return 6;
    struct mixed m;
    m.v = one;
    m.v[1] = 3.0f64;
    m.d = 0.25f64;
    if (c_mixed(m) != 8.0f64) return 7;
    u16x8 h = (u16x8)(u16)base;
    h[5] = 55u16;
    const u16x8 mixed = c_mix(h, 0xabcdu64, w);
    if (mixed[1] != 0xabcdu16 || mixed[5] != 55u16 || mixed[7] != 1u16 || mixed[0] != 1u16) return 8;
    const i32 checked = c_checks();
    if (checked != 0) return 10 + checked;
    return 0;
}
