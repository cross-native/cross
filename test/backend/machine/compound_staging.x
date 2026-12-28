// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u64 u64x2 [[ext_vector_type(2)]];

global u64x2 compound_quads[2];
global u64x2 compound_division[2];
global u128 compound_wide_input[2];
global u128 compound_wide_output[7];
global f80 compound_x87_input[2];
global f80 compound_x87_output[3];
global u32 compound_branch_trace[3];

[[noinline, runtime_only]] global void compound_divide_lanes() {
    compound_division[0] = compound_quads[0] / compound_quads[1];
    compound_division[1] = compound_quads[0] % compound_quads[1];
}

[[noinline, runtime_only]] global u32 compound_wide() {
    const u128 x = compound_wide_input[0];
    const u128 y = compound_wide_input[1];
    compound_wide_output[0] = x + y;
    compound_wide_output[1] = x - y;
    compound_wide_output[2] = x * y;
    compound_wide_output[3] = ~x;
    compound_wide_output[4] = -y;
    compound_wide_output[5] = x | y;
    compound_wide_output[6] = x & y;
    return (u32)(x == y) + 2u32 * (u32)(x != y) + 4u32 * (u32)(x == 0u128);
}

[[noinline, runtime_only]] global u32 compound_x87() {
    const f80 x = compound_x87_input[0];
    const f80 y = compound_x87_input[1];
    compound_x87_output[0] = $::sqrt($::fabs(x));
    compound_x87_output[1] = $::fmin(x, y);
    compound_x87_output[2] = $::fmax(x, y);
    return (u32)(x == y) + 2u32 * (u32)(x != y) + 4u32 * (u32)(x < y) +
           8u32 * (u32)(x == 0.0f80);
}

[[noinline, runtime_only]] global void compound_predicates(in u32 value, in f64 a, in f64 b,
                                                     in const u32* limits) {
    if ((value & 8u32) != 0u32) compound_branch_trace[0] = 1;
    if (a < b) compound_branch_trace[1] = 1;
    if (value < limits[3]) compound_branch_trace[2] = 1;
}

global u64 compound_scan_values[25];

[[noinline, runtime_only]] global uptr compound_scan(in uptr count, in u64 threshold) {
    uptr index = 0;
    while (index < count && compound_scan_values[index] < threshold) {
        ++index;
    }
    return index;
}

global u128 compound_control_output[6];
global u32 compound_shift_count;
global u64x2 compound_vector_output[2];
global f128 compound_quad_float[2];

[[noinline, runtime_only]] global u32 compound_wide_control() {
    u128 x = compound_wide_input[0];
    u128 y = compound_wide_input[1];
    i128 sx = (i128)x;
    i128 sy = (i128)y;
    u32 count = compound_shift_count;
    compound_control_output[0] = x / y;
    compound_control_output[1] = x % y;
    compound_control_output[2] = (u128)(sx / sy);
    compound_control_output[3] = (u128)(sx % sy);
    compound_control_output[4] = x << count;
    compound_control_output[5] = (u128)(sx >> count);
    return (u32)(x < y) + 2u32 * (u32)(x >= y) +
           4u32 * (u32)(sx <= sy) + 8u32 * (u32)(sx > sy);
}

[[noinline, runtime_only]] global void compound_vector_forms(in uptr index) {
    u64x2 x = compound_quads[index];
    u64x2 y = compound_quads[index ^ 1uptr];
    compound_vector_output[0] = x * y;
    compound_vector_output[1] = ~x ^ -y;
}

[[noinline, runtime_only]] global u32 compound_wide_float() {
    f128 a = compound_quad_float[0];
    f128 b = compound_quad_float[1];
    f80 extended = $::copysign((f80)(a / b), compound_x87_input[0]);
    f64 narrow = (f64)extended;
    f80 again = (f80)narrow;
    f32 single = (f32)narrow;
    return (u32)(a + b == 13.5f128) +
           2u32 * (u32)(a - b == 4.5f128) +
           4u32 * (u32)(a * b == 40.5f128) +
           8u32 * (u32)(a > b) +
           16u32 * (u32)(again == -2.0f80) +
           32u32 * (u32)((i128)extended == -2) +
           64u32 * (u32)((f80)compound_wide_input[1] == 3.0f80) +
           128u32 * (u32)((i128)narrow == -2) +
           256u32 * (u32)((i128)single == -2) +
           512u32 * (u32)((f128)narrow == -2.0f128);
}

[[noinline, runtime_only]] global u64 compound_blend(in const u64* data, in uptr count) {
    u64 sum = 0u64;
    for (uptr index = 0; index < count; ++index) {
        u64 value = data[index];
        sum += value < 9223372036854775808u64 ? value * 5u64 : ~value;
    }
    return sum;
}

[[noinline, runtime_only]] global i64 compound_widen(in const i32* data, in uptr count) {
    i64 sum = 0i64;
    for (uptr index = 0; index < count; ++index) {
        sum += (i64)data[index];
    }
    return sum;
}

typedef u32 u32x4 [[vector_size(16)]];
typedef i32 i32x4 [[vector_size(16)]];

// Returning the pointer before the increment needs the exit-edge restore.
[[noinline]] global const u32x4 *compound_nonzero(const u32x4 *p) {
    for (;;) {
        u32x4 x = *p;
        const u32x4 *old = p++;
        if (!(x[0] | x[1] | x[2] | x[3])) continue;
        return old;
    }
}

[[noinline]] global const u32x4 *compound_at_most(const u32x4 *p, const u32x4 *limit) {
    u32x4 bound = *limit;
    for (;;) {
        i32x4 x = *p <= bound;
        const u32x4 *old = p++;
        if (!(x[0] | x[1] | x[2] | x[3])) continue;
        return old;
    }
}

[[noinline]] global u32 compound_mask(const u32x4 *p, const u32x4 *q, i32x4 *saved, u32 *flag) {
    i32x4 x = *p == *q;
    *saved = x;
    if (!(x[0] | x[1] | x[2] | x[3])) *flag = 8;
    return *flag;
}

[[noinline]] global u32 compound_or_fold(const u32 *p, u32 *flag) {
    u32 bits = 0;
    for (uptr i = 0; i < 256; ++i) bits |= p[i];
    if (!bits) *flag = 9;
    return *flag;
}
