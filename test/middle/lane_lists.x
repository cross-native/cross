// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Vectors built lane by lane: from lanes of one or two others, from memory in
// order, reversed, and with a write in between, from a vector that has most
// lanes in place, and from scalars and constants.
typedef f32 float4 [[vector_size(16)]];
typedef i32 word4 [[vector_size(16)]];
typedef f64 double2 [[vector_size(16)]];
typedef u16 half8 [[vector_size(16)]];

static f32 table[16];

// Not every C ABI passes vectors.
#define LANES [[abi("x"), noinline]] global

LANES float4 swizzle(float4 v) { return (float4){ v[1], v[0], v[3], v[2] }; }
LANES float4 weave(float4 a, float4 b) { return (float4){ a[0], b[0], a[1], b[1] }; }
LANES float4 four(f32 x, f32 y, f32 z, f32 w) { return (float4){ x, y, z, w }; }
LANES word4 words(i32 x, i32 y, i32 z, i32 w) { return (word4){ x, y, z, w }; }
LANES double2 two(f64 x, f64 y) { return (double2){ x, y }; }
LANES float4 pairs(f32 x, f32 y) { return (float4){ x, y, x, y }; }
LANES float4 ahead(const f32 *p) { return (float4){ p[0], p[1], p[2], p[3] }; }
LANES float4 behind(const f32 *p) { return (float4){ p[3], p[2], p[1], p[0] }; }
LANES float4 indexed(i32 at) {
    return (float4){ table[at + 1], table[at + 2], table[at + 3], table[at + 4] };
}
LANES float4 written(f32 *p, f32 *q) {
    const f32 x = p[0], y = p[1];
    *q = 9;
    return (float4){ x, y, p[2], p[3] };
}
LANES float4 point(float4 p) { return (float4){ p[0], p[1], p[2], 1 }; }
LANES word4 halved(i32 x, i32 y) { return (word4){ x, y, 7, 8 }; }
LANES word4 spread(i32 x) { return (word4){ x, x + 1, x - 7, x + 300 }; }
LANES half8 marked(half8 v, u16 x) {
    return (half8){ v[0], v[1], x, v[3], v[4], v[5], v[6], v[7] };
}

// Every step has a reader of its own.
LANES f32 steps(f32 *p) {
    float4 v = (float4){ p[3], p[2], p[1], p[0] };
    f32 sum = 0;
    for (i32 i = 0; i < 4; ++i) {
        v[i] = (f32)(i32)v[i] + 1;
        sum = sum * 10 + v[3 - i];
    }
    return sum;
}

[[abi("x")]] static bool is(float4 v, f32 a, f32 b, f32 c, f32 d) { return v[0] == a && v[1] == b && v[2] == c && v[3] == d; }
[[abi("x")]] static bool same(word4 v, i32 a, i32 b, i32 c, i32 d) { return v[0] == a && v[1] == b && v[2] == c && v[3] == d; }

global i32 test_main() {
    for (i32 i = 0; i < 16; ++i) table[i] = (f32)i;
    const float4 a = four(1, 2, 3, 4), b = four(5, 6, 7, 8);
    if (!is(a, 1, 2, 3, 4)) return 1;
    if (!is(swizzle(a), 2, 1, 4, 3)) return 2;
    if (!is(weave(a, b), 1, 5, 2, 6)) return 3;
    if (!same(words(-1, 2, -3, 4), -1, 2, -3, 4)) return 4;
    const double2 d = two(1.5, -2.5);
    if (d[0] != 1.5 || d[1] != -2.5) return 5;
    if (!is(pairs(3, 4), 3, 4, 3, 4)) return 6;
    if (!is(ahead(table + 4), 4, 5, 6, 7)) return 7;
    if (!is(behind(table + 4), 7, 6, 5, 4)) return 8;
    if (!is(indexed(2), 3, 4, 5, 6)) return 9;
    if (!is(written(table + 8, table + 8), 8, 9, 10, 11)) return 10;
    if (!is(written(table + 9, table + 12), 9, 10, 11, 9)) return 11;
    if (!is(point(b), 5, 6, 7, 1)) return 12;
    if (!same(halved(-5, 6), -5, 6, 7, 8)) return 13;
    if (!same(spread(-2), -2, -1, -9, 298)) return 16;
    half8 h;
    for (i32 i = 0; i < 8; ++i) h[i] = (u16)(10 + i);
    h = marked(h, 65535);
    for (i32 i = 0; i < 8; ++i)
        if (h[i] != (i == 2 ? 65535 : 10 + i)) return 14;
    return steps(table) == 134 ? 0 : 15;
}

global i32 test_entry() { return test_main(); }
