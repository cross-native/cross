// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 opaque(in u32 value) { return value; }

global f32 weights[20];
global f32 readings[380];
global f32 totals[19];

[[noinline]] global void accumulate_columns() {
    for (u32 col = 0; col < 19u32; ++col) {
        f32 sum = 0.0f32;
        for (u32 k = 0; k < 20u32; ++k) {
            sum += weights[k] * readings[k * 19u32 + col];
        }
        totals[col] = sum;
    }
}

global u32 test_entry() {
    for (u32 k = 0; k < opaque(20u32); ++k) {
        weights[k] = (f32)(k + 1u32);
        for (u32 col = 0; col < opaque(19u32); ++col) {
            readings[k * 19u32 + col] = (f32)k - (f32)col;
        }
    }
    $::runtime(accumulate_columns());
    for (u32 col = 0; col < opaque(19u32); ++col) {
        if (totals[col] != 2660.0f32 - 210.0f32 * (f32)col) return 38u32;
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
