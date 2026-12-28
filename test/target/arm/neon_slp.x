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

global i32 test_main() {
    if (doubles(3, 2, 1, 4) != 126) return 1;
    if (quotients(6, 2, 8, 4) != 49) return 2;
    return 0;
}
