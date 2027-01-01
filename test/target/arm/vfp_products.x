// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Cross contributors

struct Pair { f32 x; f32 y; };
struct Transform { struct Pair a; struct Pair b; };

[[noinline]] global f32 dot(struct Transform t, f32 bias) {
    return bias + t.a.x * t.b.x + t.a.y * t.b.y;
}

[[noinline]] global f64 difference(f64 x, f64 y, f64 z) {
    return x - y * z;
}

[[noinline]] global f32 reverse(f32 x, f32 y, f32 z) {
    return y * z - x;
}

// The accumulator still has a use after both products.
[[noinline]] global f32 live(f32 x, f32 y, f32 z) {
    return (x + y * z) * (x - y * y) + x;
}

union Bits { f32 x; u32 i; };

[[noinline]] global f32 round_trip(f32 x) {
    union Bits from;
    union Bits to;
    from.x = x;
    to.i = from.i;
    return to.x;
}

static void diffuse(f32 *a, f32 *b, f32 *c, f32 *d, f32 *e, f32 *f) {
    f32 u = *a, v = *b, w = *c, x = *d, y = *e, z = *f;
    f32 p = u+v, q = w+x, r = y+z;
    f32 s = u-v, t = w-x, h = y-z;
    *a = p + q + r + s + t + h * 2;
    *b = p - q + r - s + t - h * 3;
    *c = p + q - r - s - t + h * 4;
    *d = p - q - r + s - t - h * 5;
    *e = p + r - q + s - h + t * 2;
    *f = p - r + q - s + h - t * 2;
}

[[noinline]] global void sweep(f32 *p, i32 n) {
    for (i32 i = 0; i < n; ++i)
        diffuse(&p[i], &p[i+1], &p[i+2], &p[i+3], &p[i+4], &p[i+5]);
    for (i32 i = 0; i < n; ++i)
        diffuse(&p[i+5], &p[i+4], &p[i+3], &p[i+2], &p[i+1], &p[i]);
}

[[noinline]] global void colors(const u8 *p, const u8 *q, const u8 *r, f32 *d, i32 n) {
    for (i32 i = 0; i < n; ++i) {
        f32 x = p[i], y = q[i], z = r[i];
        d[i] = x*3 + y*4 + z*5;
    }
}

global i32 test_main() {
    u8 p[4] = {1,2,3,4};
    f32 result[2];
    colors(p, p+1, p+2, result, 2);
    if (result[0] != 26 || result[1] != 38) return 9;
    f32 data[6] = {1,2,3,4,5,6};
    sweep(data, 1);
    if (data[0] != -23 || data[1] != 35 || data[2] != 30 ||
        data[3] != -51 || data[4] != 64 || data[5] != -5) return 8;
    struct Transform t = {{3.0f32, 4.0f32}, {-5.0f32, 2.0f32}};
    if (dot(t, 4.0f32) != -3.0f32) return 1;
    if (difference(2.0, 5.0, 3.0) != -13.0) return 2;
    if (reverse(2.0f32, 5.0f32, 3.0f32) != 13.0f32) return 3;
    if (live(2.0f32, 3.0f32, 4.0f32) != -96.0f32) return 4;
    // The product rounds to one before the subtraction.
    if (difference(1.0, 0x1.0000000000001p0, 0x1.ffffffffffffep-1) != 0.0) return 5;
    if (reverse(1.0f32, 0x1.000002p0f32, 0x1.fffffcp-1f32) != 0.0f32) return 6;
    if (round_trip(-3.5f32) != -3.5f32) return 7;
    return 0;
}
