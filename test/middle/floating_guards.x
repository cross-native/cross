// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 visits;
[[noinline]] static void visit(u32 n) { visits += n; }

[[noinline]] global void below(f32 value, f32 limit) {
    if (!(value < limit)) return;
    visit(1);
}

[[noinline]] global void scan(const f32 *values, u32 count, f32 low, f32 high) {
    for (u32 i = 0; i < count; ++i) {
        f32 v = values[i];
        if (v < low || !(v < high)) continue;
        visit(i + 1);
    }
}

[[noinline]] global void both(f64 a, f64 b, f64 limit) {
    if (!(a <= limit) && b != limit) visit(8);
}

[[noinline]] global u32 shared(f32 a, f32 b, f32 c, u32 mode) {
    bool p = a < b;
    if (mode) {
        if (!p) visit(2);
    }
    // Another comparison and a call can overwrite the condition flags.
    if (b < c) visit(4);
    if (p) visit(16);
    return (u32)p;
}

[[noinline]] global void two_branches(f32 a, f32 b, u32 mask) {
    bool p = a < b;
    if (mask & 1) {
        if (p) visit(32);
    }
    if (mask & 2) {
        if (!p) visit(64);
    }
}

global u32 test_entry() {
    const f32 nan = 0.0f32 / 0.0f32;
    f32 values[] = {nan, -1.0f32, -0.0f32, 0.0f32, 1.0f32, 2.0f32};
    visits = 0;
    below(nan, 2.0f32);
    below(1.0f32, nan);
    below(-0.0f32, 0.0f32);
    if (visits != 0) return 1;
    below(0.0f32, 1.0f32);
    scan(values, 6, 0.0f32, 2.0f32);
    if (visits != 13) return 2;
    scan(values, 6, 0.0f32, nan);
    both(0.0f64, 2.0f64, -0.0f64);
    both(2.0f64, 1.0f64, 1.0f64);
    if (visits != 13) return 3;
    both((f64)nan, 2.0f64, 1.0f64);
    if (visits != 21) return 4;
    if (shared(1.0f32, 2.0f32, 3.0f32, 1) != 1 || visits != 41) return 5;
    if (shared(nan, 2.0f32, 3.0f32, 1) != 0 || visits != 47) return 6;
    if (shared(2.0f32, nan, 3.0f32, 0) != 0 || visits != 47) return 7;
    two_branches(1.0f32, 2.0f32, 3);
    two_branches(nan, 2.0f32, 3);
    two_branches(1.0f32, 2.0f32, 2);
    two_branches(-0.0f32, 0.0f32, 1);
    if (visits != 143) return 8;
    return 0;
}

global u32 test_main() { return test_entry(); }
