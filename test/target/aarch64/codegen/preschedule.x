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
    return 0;
}
