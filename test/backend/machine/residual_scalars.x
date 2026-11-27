// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global f32 residual_uw_to_float(in u64 value) { return (f32)value; }
global f64 residual_uw_to_double(in u64 value) { return (f64)value; }
global u64 residual_float_to_uw(in f32 value) { return (u64)value; }
global u64 residual_double_to_uw(in f64 value) { return (u64)value; }
global f64 residual_minimum(in f64 a, in f64 b) { return $::fmin(a, b); }
global f32 residual_maximum(in f32 a, in f32 b) { return $::fmax(a, b); }

global i64 residual_signed_widen(in i8 value) { return (i64)value; }
global u64 residual_unsigned_widen(in u32 a, in u32 b) { return (u64)(a + b); }

global bool residual_same(in f64 a, in f64 b) { return a == b; }
global bool residual_ordered(in f64 a, in f64 b) { return a < b; }

global f64 residual_select(in f64 a, in f64 b, in f64 x, in f64 y) {
    return a < b ? x : y;
}

global f64 residual_float_math(in f32 a, in f32 b, in const f32 *factor) {
    f32 product = (a + b) * *factor;
    return (f64)(-product / b) - 0.5;
}

global i32 residual_round_trip(in i32 value) {
    return (i32)((f32)value * 0.5f32);
}

global f64 residual_phi(in bool literal, in bool negative) {
    if (literal) {
        if (negative) return -2.5;
        return 0.0;
    }
    return 3.75;
}

global void residual_wide_copy(in u128 *to, in const u128 *from, in i8 adjust) {
    u128 value = *from;
    *to = value + (u128)(i128)adjust;
}
