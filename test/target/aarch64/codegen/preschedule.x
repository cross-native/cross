// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u64 place(const u64 *p, const u32 *q, u64 x, u64 y) {
    u64 left = (*p + 16) ^ x;
    u64 right = (u64)(*q + 3u32) ^ y;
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
    return 0;
}
