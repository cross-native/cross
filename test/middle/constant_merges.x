// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Joins of floating constants whose definitions stand in a block that joins
// other floating constants: under a size goal MIPS merges the bits of each
// and transfers them once behind the join.

// The loop's constants are hoisted into the join of `way`.
[[noinline]] global f32 steps(in i32 side, in i32 n, in const f32 *v) {
    const f32 way = side ? 1.5f32 : -2.5f32;
    f32 sum = 0.0f32;
    for (i32 i = 0; i < n; i++) {
        sum = sum * 0.5f32 + (v[i] < 0.0f32 ? 0.25f32 : 0.75f32);
        sum = sum + v[i] * 3.0f32;
    }
    return sum * way;
}

[[noinline]] global f32 later(in i32 a, in i32 b, in f32 s) {
    const f32 x = a ? 1.5f32 : -2.5f32;
    f32 u = 7.0f32, y = 3.0f32;
    if (b) y = 4.0f32;
    return x * s + y * (s + u);
}

global i32 test_entry() {
    const f32 v[3] = { 1, -2, 4 };
    // 3.75; 1.875 + 0.25 - 6; -1.9375 + 0.75 + 12
    if (steps(1, 3, v) != 10.8125f32 * 1.5f32 || steps(0, 3, v) != 10.8125f32 * -2.5f32) return 1;
    if (later(1, 0, 2.0f32) != 3.0f32 + 27.0f32 || later(0, 1, 2.0f32) != -5.0f32 + 36.0f32) return 2;
    return 0;
}
global i32 test_main() { return test_entry(); }
