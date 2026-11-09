// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// o32 passes a floating argument that follows an integer one in integer
// registers: f32 values and constants in a1 and a2, an f64 in the a2-a3
// pair. The caller moves each word from its FPR into its register directly.

[[abi("o32"), noinline]] global f32 scale_pair(in i32 count, in f32 a, in f32 b) {
    return (f32)count + a * b;
}

[[abi("o32"), noinline]] global f64 offset_wide(in i32 count, in f64 value) {
    return (f64)count + value;
}

[[abi("o32"), noinline]] global f32 leading_float(in f32 first, in i32 count, in f32 last) {
    return first * (f32)count - last;
}

[[noinline]] global f32 call_pair(in f32 a, in f32 b) {
    return scale_pair(3, a, b) + scale_pair(1, 0.0f32, 1.0f32);
}

[[noinline]] global f64 call_wide(in f64 value) {
    return offset_wide(5, value);
}

[[noinline]] global f32 call_leading(in f32 a, in f32 b) {
    return leading_float(a, 4, b);
}

global u32 test_entry() {
    if (call_pair($::runtime(2.5f32), $::runtime(4.0f32)) != 14.0f32) return 1u32;
    if (call_wide($::runtime(0.25f64)) != 5.25f64) return 2u32;
    if (call_leading($::runtime(1.5f32), $::runtime(0.5f32)) != 5.5f32) return 3u32;
    return 0u32;
}
