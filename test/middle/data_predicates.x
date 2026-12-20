// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only, link_name("data_sign")]]
global f32 data_sign(in const f32 *p, in f32 factor) {
    f32 v = p[0] * factor;
    if (v < 0.0f32) return v - 2.0f32;
    else return v + 3.0f32;
}

[[noinline, runtime_only, link_name("bound_test")]]
global f32 bound_test(in const f32 *p, in f32 factor) {
    f32 v = p[0] * factor;
    if (v < 12.0f32) return v - 2.0f32;
    else return v + 3.0f32;
}

[[noinline, runtime_only, link_name("mixed_sign")]]
global u32 mixed_sign(in const i32 *p, in i32 mask, in u32 a, in u32 b) {
    if ((p[0] ^ mask) >= 0) return ((a + b) ^ a) - b;
    else return ((b - a) ^ b) + a;
}

[[noinline, runtime_only, link_name("error_test")]]
global u32 error_test(in const i32 *p, in i32 mask, in u32 a, in u32 b) {
    if ((p[0] ^ mask) != 0) return ((a + b) ^ a) - b;
    else return ((b - a) ^ b) + a;
}

[[noinline, runtime_only, link_name("wide_mask")]]
global u32 wide_mask(in const i32 *p, in u32 a, in u32 b) {
    if ((p[0] & 15) == 0) return ((a + b) ^ a) - b;
    else return ((b - a) ^ b) + a;
}

[[noinline, runtime_only, link_name("observe")]]
global void observe(in i32 *p, in bool negative) {
    p[0] = negative ? 8 : 2;
}

[[noinline, runtime_only, link_name("saved_sign")]]
global f32 saved_sign(in const f32 *p, in f32 factor, in i32 *dest) {
    f32 v = p[0] * factor;
    bool negative = v < 0.0f32;
    if (v < 16.0f32) observe(dest, negative);
    return negative ? -v : v;
}

global u32 test_entry() {
    f32 f = 2.0f32;
    if (data_sign(&f, -3.0f32) != -8.0f32 || data_sign(&f, 0.0f32) != 3.0f32 ||
        data_sign(&f, 4.0f32) != 11.0f32) return 1;
    if (bound_test(&f, 5.0f32) != 8.0f32 || bound_test(&f, 6.0f32) != 15.0f32) return 2;
    i32 x = 6;
    if (mixed_sign(&x, 6, 3, 8) != 0 || mixed_sign(&x, -1, 3, 8) != 16) return 3;
    if (error_test(&x, -1, 3, 8) != 0 || error_test(&x, 6, 3, 8) != 16) return 4;
    if (wide_mask(&x, 3, 8) != 16) return 5;
    x = 16;
    if (wide_mask(&x, 3, 8) != 0) return 6;
    if (saved_sign(&f, -3.0f32, &x) != 6.0f32 || x != 8) return 7;
    if (saved_sign(&f, 2.0f32, &x) != 4.0f32 || x != 2) return 8;
    if (saved_sign(&f, 9.0f32, &x) != 18.0f32 || x != 2) return 9;
    return 0;
}

global u32 test_main() { return test_entry(); }
