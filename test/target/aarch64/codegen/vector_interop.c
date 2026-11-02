// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C side of vector_interop.x, compiled by Clang: AAPCS64 functions with
// 64- and 128-bit vector arguments and results in SIMD and floating-point
// registers and on the stack, homogeneous short-vector aggregates, and a
// record with a vector member passed by reference, which Cross code calls
// and which call Cross functions.

typedef unsigned int u32x4 __attribute__((vector_size(16)));
typedef unsigned int u32x2 __attribute__((vector_size(8)));
typedef unsigned short u16x8 __attribute__((vector_size(16)));
typedef float f32x4 __attribute__((vector_size(16)));
typedef float f32x2 __attribute__((vector_size(8)));
typedef double f64x2 __attribute__((vector_size(16)));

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
    double d;
};

// The copy that Clang calls for records, which freestanding code supplies.
void *memcpy(void *to, const void *from, unsigned long size) {
    volatile unsigned char *destination = to;
    const volatile unsigned char *source = from;
    for (unsigned long index = 0; index < size; ++index) destination[index] = source[index];
    return to;
}

u32x4 cross_twice(u32x4 v);
f64x2 cross_many(f64x2 a0, f64x2 a1, f64x2 a2, f64x2 a3, f64x2 a4, f64x2 a5, f64x2 a6, f64x2 a7,
                 f64x2 a8, f32x2 a9, double a10);
struct pair4 cross_swap(struct pair4 p, float scale);
struct triple2 cross_rotate(struct triple2 t, u32x2 add);
u16x8 cross_mix(u16x8 a, unsigned long long b, u32x2 c);

u32x4 c_add(u32x4 a, u32x4 b) { return a + b * 2; }

f32x4 c_scale(f32x4 v, float s) { return v * s; }

u32x2 c_short(u32x2 a, u32x2 b) { return a - b; }

f64x2 c_many(f64x2 a0, f64x2 a1, f64x2 a2, f64x2 a3, f64x2 a4, f64x2 a5, f64x2 a6, f64x2 a7,
             f64x2 a8, f32x2 a9, double a10) {
    f64x2 r = a0 + a1 * 2 + a2 * 3 + a3 * 4 + a4 * 5 + a5 * 6 + a6 * 7 + a7 * 8 + a8 * 9;
    r[0] += a9[0] * 10 + a10;
    r[1] += a9[1] * 10;
    return r;
}

struct pair4 c_swap(struct pair4 p, float scale) {
    struct pair4 r = {p.b * scale, p.a + scale};
    return r;
}

struct triple2 c_rotate(struct triple2 t, u32x2 add) {
    struct triple2 r = {t.y + add, t.z + add, t.x + add};
    return r;
}

double c_mixed(struct mixed m) { return m.v[0] + m.v[1] * 2 + m.d * 4; }

u16x8 c_mix(u16x8 a, unsigned long long b, u32x2 c) {
    u16x8 r = a;
    r[1] = (unsigned short)b;
    r[7] = (unsigned short)c[1];
    return r;
}

// Calls of the Cross functions, which return 0 or the number of a failed
// check.
int c_checks(void) {
    u32x4 v = {1, 2, 3, 4};
    u32x4 t = cross_twice(v);
    if (t[0] != 2 || t[3] != 8) return 1;
    f64x2 one = {1, 1};
    f32x2 small = {0.5f, 0.25f};
    f64x2 m = cross_many(one, one, one, one, one, one, one, one, one, small, 3.0);
    if (m[0] != 45 + 5 + 3 || m[1] != 45 + 2.5) return 2;
    struct pair4 p = {{1, 2, 3, 4}, {5, 6, 7, 8}};
    struct pair4 s = cross_swap(p, 2.0f);
    if (s.a[0] != 10 || s.a[3] != 16 || s.b[0] != 3 || s.b[3] != 6) return 3;
    struct triple2 r = {{1, 2}, {3, 4}, {5, 6}};
    u32x2 add = {10, 20};
    struct triple2 q = cross_rotate(r, add);
    if (q.x[0] != 13 || q.x[1] != 24 || q.y[0] != 15 || q.z[1] != 22) return 4;
    u16x8 h = {1, 2, 3, 4, 5, 6, 7, 8};
    u32x2 c = {0x10009, 0x2000b};
    u16x8 x = cross_mix(h, 0x123456789ull, c);
    if (x[0] != 1 || x[1] != 0x6789 || x[6] != 7 || x[7] != 0xb) return 5;
    return 0;
}
