// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union float_word { f32 f; u32 u; };

static volatile u32 left_branch;
static volatile u32 right_branch;

[[noinline]] static f32 transform(in f32 *results, in f32 x, in f32 y, in f32 z, in u32 choice) {
    f32 scale, bias, factor;
    if (choice) {
        left_branch = 1u32;
        scale = x * 2.0f32;
        bias = y + 3.0f32;
        factor = z - 5.0f32;
    } else {
        right_branch = 3u32;
        scale = y + 5.0f32;
        bias = z - 2.0f32;
        factor = x * 4.0f32;
    }
    const f32 a = (x / 1.25f32 + x) / (x + 2.0f32);
    const f32 b = (y / 1.25f32 + y) / (y + 2.0f32);
    const f32 c = (z / 1.25f32 + z) / (z + 2.0f32);
    results[0] = a;
    results[1] = b;
    results[2] = c;
    return (scale + bias) * factor;
}

[[noinline]] static f32 ordered(in const f32 *x, in const f32 *y, in u32 n) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < n; ++i) sum = sum + x[i] * y[i];
    return sum;
}

global i32 test_main() {
    f32 results[3];
    union float_word w;
    w.u = 0x80000000u32;
    transform(results, w.f, w.f, w.f, 0u32);
    for (u32 i = 0; i < 3u32; ++i) {
        w.f = results[i];
        if (w.u != 0x80000000u32) return 1;
    }
    w.u = 0x7fc01234u32;
    transform(results, w.f, w.f, w.f, 1u32);
    for (u32 i = 0; i < 3u32; ++i) if (results[i] == results[i]) return 2;
    transform(results, w.f, -0.0f32, 0.0f32, 1u32);
    if (results[0] == results[0]) return 4;
    w.f = results[1];
    if (w.u != 0x80000000u32) return 5;
    w.f = results[2];
    if (w.u != 0u32) return 6;
    if (transform(results, 1.0f32, 2.0f32, 3.0f32, 0u32) != 32.0f32) return 7;
    if (transform(results, 1.0f32, 2.0f32, 3.0f32, 1u32) != -14.0f32) return 8;
    f32 x[37];
    f32 y[37];
    volatile f32 scalar = 0.0f32;
    for (u32 i = 0; i < 37u32; ++i) {
        x[i] = i % 4u32 == 0u32 ? 16777216.0f32 :
               i % 4u32 == 2u32 ? -16777216.0f32 : 1.0f32;
        y[i] = 1.0f32;
        scalar = scalar + x[i] * y[i];
        if (ordered(x, y, i + 1u32) != scalar) return 3;
    }
    return 0;
}
