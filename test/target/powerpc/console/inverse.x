// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void normalize(f32 *dst, const f32 *x, const f32 *y) {
    f32 a = x[0], b = x[1], c = y[0], d = y[1];
    dst[0] = a / $::sqrt(c);
    dst[1] = b / $::sqrt(d);
}

[[noinline]] global f32 reciprocal(f32 x) { return 1.0f32 / $::sqrt(x); }
[[noinline]] global f64 scaled_inverse(f64 x, f64 y) { return x / $::sqrt(y); }

global i32 inverse_roots() {
    f32 x[2] = { 2.0f32, 9.0f32 };
    f32 y[2] = { 2.0f32, 36.0f32 };
    normalize(x, x, y);
    if ($::fabs(x[0] - 1.41421356f32) > 0.000001f32) return 71;
    if ($::fabs(x[1] - 1.5f32) > 0.000001f32) return 72;
    if (reciprocal(0x1p-126f32) != 0x1p63f32) return 73;
    if ($::fabs(scaled_inverse(3.0f64, 2.0f64) - 2.1213203435596424f64) > 0.000000000000002f64) return 74;
    return 0;
}
