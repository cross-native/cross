// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../middle/floating_environment/soft_arithmetic.x"

[[abi(C_ABI)]] global f64 external_value(f32 x, i32 tag, f64 y, f32 z, f64 a, f64 b,
                                          i32 u, i32 v, f32 t, f64 d);
[[abi(C_ABI)]] global f32 external_single(f64 x, f32 y);

global volatile f64 saved;
[[abi(C_ABI)]] global f64 cross_value(f32 x, i32 tag, f64 y, f32 z, f64 a, f64 b,
                                          i32 u, i32 v, f32 t, f64 d) {
    saved = tag == 19 ? y + x : a;
    return external_value(z, tag, saved, x, b, a, v, u, t, d) * 0.5;
}
[[abi(C_ABI)]] global f32 cross_single(f64 x, f32 y) {
    return external_single(x, y) + 0.5f32;
}
[[abi(C_ABI)]] global f64 cross_sum(f64 a, f64 b, f64 c) {
    return (a + b) + c;
}
[[abi(C_ABI)]] global f32 cross_product(f32 x, f32 y, f32 z) {
    return x * y * z;
}
[[abi(C_ABI)]] global f64 cross_double_product(f64 x, f64 y, f64 z) {
    return x * y * z;
}
[[abi(C_ABI)]] global f32 cross_scale(i32 x) {
    return (f32)(u8)x * -0x1.000002p0f32;
}
[[abi(C_ABI)]] global f32 cross_scale_signed(i32 x) {
    return -0x1.000002p0f32 * (f32)(i8)x;
}
[[abi(C_ABI)]] global f64 cross_difference(f64 x, f64 y, f64 z) {
    return x - y - z;
}
[[abi(C_ABI)]] global f64 cross_quotient(f64 x, f64 y, f64 z) {
    return (x / y) / z;
}
[[abi(C_ABI)]] global f32 cross_narrow(f64 x, f64 y) {
    return (f32)x - (f32)y;
}
[[abi(C_ABI)]] global i32 cross_order(f64 x, f64 y, i32 check) {
    if ($::expect(check != 0, 0)) return (x < y) + 2 * (y < x);
    return -1;
}
[[abi(C_ABI)]] global i32 cross_check() { return test_main(); }

// Both differences retain the low bits beyond the precision of f64.
[[abi(C_ABI)]] global f64 cross_local_quad(u64 a, u64 b) {
    f128 x = (f128)a, y = (f128)b;
    volatile f128 sum = x + y;
    return (f64)(sum - x) + (f64)(x - (x - y));
}

[[abi(C_ABI)]] global f64 external_variadic(i32 tag, ...);
[[abi(C_ABI), variadic(void *args "va_list")]]
global f64 cross_variadic(i32 tag, ...) {
    f64 a = $::variadic_next(args, f64);
    f64 b = $::variadic_next(args, f64);
    f64 c = $::variadic_next(args, f64);
    f64 d = $::variadic_next(args, f64);
    return external_variadic(tag, d, c, b, a);
}

#if defined(C_QUAD)
[[abi(C_ABI)]] global f128 external_quad(i32 tag, f128 x, f128 y, i32 last, f128 stacked);
global volatile f128 quad_storage;
[[abi(C_ABI)]] global f128 cross_quad(i32 tag, f128 a, f128 b) {
    quad_storage = tag == 9 ? a : b;
    f128 x = quad_storage;
    quad_storage = external_quad(tag, x, b, 42, x * b);
    return quad_storage;
}
#endif
