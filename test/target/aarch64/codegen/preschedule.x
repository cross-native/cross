// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 place(const u64 *p, const u32 *q, u64 x, u64 y) {
    u64 left = (*p + 16) ^ x;
    u32 loaded = *q;
    u64 right = (u64)(loaded + 3u32) ^ y;
    return left + right;
}

[[noinline, runtime_only]]
global f64 floats(const f64 *p, const f64 *q, f64 x, f64 y) {
    f64 a = (*p + x) - y;
    f64 b = (*q - x) + y;
    return a - b;
}

[[noinline, runtime_only]]
global u64 ordered(const volatile u64 *p, u64 *q, u64 x, u64 y) {
    u64 left = (*p + 16) ^ x;
    *q = left;
    u64 right = (*p + 3) ^ y;
    return left + right;
}

[[noinline, runtime_only]]
global u64 pressure(const u64 *p, u64 x, u64 y) {
    u64 left = (p[0] + 16) ^ x;
    u64 right = (p[2] + 3) ^ y;
    return left + right + p[4];
}

[[noinline, runtime_only]]
global u64 products(u64 a, u64 b, u64 c, u64 d) {
    u64 first = ((a * b) ^ 7) + 4;
    u64 second = ((c * d) ^ 9) + 8;
    return first ^ second;
}

[[noinline, runtime_only]]
global u64 pipeline(u64 a, u64 b, u64 c, u64 d) {
    u64 first = (a * b) >> 2;
    u64 second = (b * c) >> 3;
    u64 third = (c * d) >> 4;
    u64 fourth = (d * a) >> 5;
    return (first + second) ^ (third + fourth);
}

typedef f32 floats4 [[vector_size(16)]];
[[noinline, runtime_only]]
global floats4 packed_products(floats4 a, floats4 b, floats4 c, floats4 d) {
    floats4 first = a * b + c;
    first = first * d + b;
    floats4 second = c * d + a;
    second = second * b + d;
    return first - second;
}
[[noinline, runtime_only]]
global f32 scalar_products(f32 a, f32 b, f32 c, f32 d) {
    f32 first = a * b + c;
    first = first * d + b;
    f32 second = c * d + a;
    second = second * b + d;
    return first - second;
}

[[noinline, runtime_only]]
global u64 late_pressure(const u64 *p, const u32 *q, volatile u64 *sink) {
    u64 left = (*p + 16) ^ 7u64;
    u64 right = (u64)(*q + 3u32) ^ 1u64;
    *sink = left + right;
    u64 a = sink[0];
    u64 b = sink[1];
    u64 c = sink[2];
    u64 d = sink[3];
    u64 e = sink[4];
    return ((a + e) ^ (b + d)) + c;
}

[[noinline, runtime_only]]
global u32 scale_add(u32 a, u32 b) {
    return a * 19u32 + b;
}

[[noinline, runtime_only]]
global i64 sums(i32 a, i32 b, i32 c, i32 d, i32 e, i32 f, i32 g, i32 h) {
    i64 x = (i64)a * b + (i64)b * c + (i64)c * d + (i64)d * e +
            (i64)e * f + (i64)f * g + (i64)g * h + (i64)h * a;
    i64 y = (i64)a * c + (i64)b * d + (i64)c * e + (i64)d * f +
            (i64)e * g + (i64)f * h + (i64)g * a + (i64)h * b;
    i64 z = (i64)a * d + (i64)b * e + (i64)c * f + (i64)d * g +
            (i64)e * h + (i64)f * a + (i64)g * b + (i64)h * c;
    return x ^ y ^ z;
}

[[noinline, runtime_only]]
global f32 stagger(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f) {
    f32 x = a * b + c;
    f32 z = x * e;
    f32 y = d * e + f;
    return (z - y * a) + x + z + y;
}

[[noinline, runtime_only]]
global i64 half_sum(i16 a, i16 b, i64 x) {
    return x + (i64)(a * b);
}

[[noinline, runtime_only]]
global i64 half_difference(i8 a, i16 b, i64 x) {
    return x - (i64)(a * b);
}

[[noinline, runtime_only]]
global i64 truncated_product(u16 a, u16 b, i64 x) {
    return x + (i64)(i32)((u32)a * (u32)b);
}

[[noinline, runtime_only]]
global void scatter(f32 *p, f32 *q, f32 a, f32 b, f32 c, f32 d) {
    *p = a * b - c * d;
    *q = a * c + b * d;
}

[[noinline, runtime_only]]
global void two_sums(const u64 *a, const u64 *b, u64 *totals) {
    u64 a0 = a[0], a1 = a[1], a2 = a[2];
    u64 b0 = b[0], b1 = b[1], b2 = b[2];
    totals[0] = a0 * b0 + a1 * b1 + a2 * b2;
    totals[1] = a0 * b1 + a1 * b2 + a2 * b0;
}

global u32 test_main() {
    u64 a[5] = {7, 4, 11, 8, 17};
    u64 b = 8;
    u32 c = 11;
    f64 x = 7.0;
    f64 y = 11.0;
    if (place(a, &c, 3, 4) != 30) return 1;
    if (floats(&x, &y, 3.0, 4.0) != -6.0) return 2;
    if (ordered(a, &b, 3, 4) != 34 || b != 20) return 3;
    if (pressure(a, 3, 4) != 47) return 4;
    if (products(3, 5, 7, 9) != 50) return 5;
    u64 sink[5] = {0, 1, 2, 3, 4};
    if (late_pressure(a, &c, sink) != 41 || sink[0] != 31) return 6;
    if (pipeline(8, 7, 9, 6) != 17) return 7;
    if (scalar_products(1.0f32, 2.0f32, 3.0f32, 4.0f32) != -8.0f32) return 8;
    floats4 diff = packed_products((floats4)1.0f32, (floats4)2.0f32,
                                   (floats4)3.0f32, (floats4)4.0f32);
    for (u32 i = 0; i < 4; ++i)
        if (diff[i] != -8.0f32) return 9;
    if (sums(1, 2, 3, 4, 5, 6, 7, 8) != 188) return 10;
    if (stagger(1.0f32, 2.0f32, 3.0f32, 4.0f32, 5.0f32, 6.0f32) != 55.0f32) return 11;
    if (scale_add(7, 13) != 146) return 12;
    if (half_sum(-32768, -32768, -1) != 1073741823) return 13;
    if (half_difference(-128, -32768, 9) != -4194295) return 14;
    if (truncated_product(65535, 65535, 5) != -131066) return 15;
    f32 z = 0.0f32;
    scatter(&z, &z, 1.0f32, 2.0f32, 3.0f32, 4.0f32);
    if (z != 11.0f32) return 16;
    u64 first[3] = {2, 3, 5};
    u64 second[3] = {7, 11, 13};
    u64 totals[2];
    two_sums(first, second, totals);
    if (totals[0] != 112 || totals[1] != 96) return 17;
    return 0;
}
