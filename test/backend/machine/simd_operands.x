// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f64 f64x8 [[vector_size(64)]];
global f64x8 simd_input[4];
global f64x8 simd_output[4];
global u32 simd_iterations;

[[abi("sysv_abi")]] void simd_tick();

global void simd_pressure() {
    register f64x8 a = simd_input[0];
    register f64x8 b = simd_input[1];
    register f64x8 c = simd_input[2];
    register f64x8 d = simd_input[3];
    for (u32 i = 0; i < simd_iterations; ++i) {
        simd_tick();
        register f64x8 old = a;
        a = b;
        b = c;
        c = old;
        d = b * 2.0 + d;
    }
    simd_output[0] = a;
    simd_output[1] = b;
    simd_output[2] = c;
    simd_output[3] = d;
}
