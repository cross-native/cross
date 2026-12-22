// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void update(in f32 *d, in const f32 *a, u32 n, f32 scale) {
    for (u32 i = 0; i < n; ++i) d[i] = a[i] * scale + d[i];
}

[[noinline]] global void complex_product(in f32 *d, in const f32 *a, in const f32 *b) {
    f32 r = a[0] * b[0] - a[1] * b[1];
    f32 i = a[0] * b[1] + a[1] * b[0];
    d[0] = r;
    d[1] = i;
}

[[noinline]] global f32 ordered(in const f32 *a, in const f32 *b, u32 n) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) sum += a[i] * b[i];
    return sum;
}

[[noinline]] global f32 total(in const f32 *a, u32 n) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) sum += a[i];
    return sum;
}

[[noinline]] global f32 sign_choice(f32 x, f32 a, f32 b) {
    return x >= 0.0f32 ? a : b;
}

[[noinline]] global void signs(in const f32 *x, in f32 *d, u32 n) {
    for (u32 i = 0; i < n; ++i) d[i] = x[i] >= 0.0f32 ? 1.0f32 : -1.0f32;
}

[[noinline]] global u8 bounded(f32 x) {
    x = x < 0.0f32 ? 0.0f32 : x;
    x = x > 255.0f32 ? 255.0f32 : x;
    return (u8)(i32)x;
}

[[noinline]] global void clamp(in f32 *x, in u8 *d) {
    for (u32 i = 0; i < 8; ++i) {
        f32 v = x[i];
        v = v < 0.0f32 ? 0.0f32 : v;
        v = v > 255.0f32 ? 255.0f32 : v;
        d[i] = (u8)(i32)v;
    }
}

global i32 loops() {
    f32 data[24];
    volatile f32 expected[24];
    for (u32 n = 0; n <= 9; ++n) {
        for (u32 start = 0; start < 14; ++start) {
            for (u32 i = 0; i < 24; ++i) {
                data[i] = (f32)(i + 1u32);
                expected[i] = data[i];
            }
            update(data + start, data + 2, n, 3.0f32);
            for (u32 i = 0; i < n; ++i) expected[start+i] = expected[i+2] * 3.0f32 + expected[start+i];
            for (u32 i = 0; i < 24; ++i) if (expected[i] != data[i]) return 30;
        }
    }
    f32 a[] = {2, 3, 4, 5};
    complex_product(a, a, a + 2);
    if (a[0] != -7 || a[1] != 22) return 31;
    f32 x[] = {16777216, 1, -16777216, 1, 2, -3, 7, 5, -8};
    f32 y[] = {1, 1, 1, 1, 2, 2, 3, 3, 4};
    f32 dot = 0.0f32, sum = 0.0f32;
    for (u32 n = 0; n <= 9; ++n) {
        if (ordered(x, y, n) != dot || total(x, n) != sum) return 32;
        if (n < 9) {
            dot += x[n] * y[n];
            sum += x[n];
        }
    }
    union fp { f32 f; u32 u; };
    union fp nan;
    nan.u = 0x7fc01234u32;
    f32 tests[] = {0, -0.0f32, -1, 1, 2.25f32, -1.5f32, 257, 65537, nan.f, nan.f};
    u8 bytes[8];
    clamp(tests, bytes);
    signs(tests, data, 10u32);
    for (u32 j = 0; j < 10; ++j) {
        f32 wanted = j == 2 || j == 5 || j >= 8 ? -1.0f32 : 1.0f32;
        if (data[j] != wanted || sign_choice(tests[j], 1.0f32, -1.0f32) != wanted) return 33;
        if (j < 8 && bytes[j] != bounded(tests[j])) return 34;
    }
    return 0;
}
