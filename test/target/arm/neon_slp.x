// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Independent scalar trees can look profitable to pack after vector
// legalization. Advanced SIMD lacks f64 arithmetic and f32 division.
[[noinline, runtime_only]] global f64 doubles(f64 a, f64 b, f64 c, f64 d) {
    return (a*b + a*b*b + a*b*b*b) + (c*d + c*d*d + c*d*d*d);
}

[[noinline, runtime_only]] global f32 quotients(f32 a, f32 b, f32 c, f32 d) {
    return (a/b + a*b) + (c/d + c*d);
}

[[noinline]] global void scale(i32 *a, u32 *b, f32 k) {
    for (i32 i = 0; i < 16; ++i) a[i] = (i32)((f32)a[i]*k);
    for (i32 i = 0; i < 16; ++i) b[i] = (u32)((f32)b[i]*k);
}

global i32 test_main() {
    i32 a[16];
    u32 b[16];
    for (i32 i = 0; i < 16; ++i) {
        a[i] = i - 8;
        b[i] = 0x80000000u32 + ((u32)i << 20);
    }
    scale(a, b, 0.5f32);
    for (i32 i = 0; i < 16; ++i) {
        if (a[i] != (i - 8)/2 || b[i] != 0x40000000u32 + ((u32)i << 19)) return 3;
    }
    if (doubles(3, 2, 1, 4) != 126) return 1;
    if (quotients(6, 2, 8, 4) != 49) return 2;
    return 0;
}
