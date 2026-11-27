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

[[noinline, runtime_only]] global uptr compound_scan(in const u64* values, in uptr count,
                                                in u64 threshold) {
    uptr index = 0;
    while (index < count && values[index] < threshold) {
        ++index;
    }
    return index;
}
