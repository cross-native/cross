// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls under the models of floating_abi.xm: "general-floats" passes and
// returns floating values in general registers and preserves all of v16,
// "vector-floats" passes them in v20, v21, and the preserved v9 and returns
// them in v30. floating_abi_probe.s calls both from assembly and checks v16.
// test_main returns 0, or the number of the failed check.

volatile f64 v_cell = 0.0;

static f64 h64(in f64 x) { v_cell = x; return v_cell; }

[[abi("general-floats"), noinline]]
global f64 g_scale(in f64 x, in f32 y) {
    const f64 a = x * y;
    const f64 b = a + x;
    return b * 0.5 + a * 0.5 - x * 0.5;
}

[[abi("vector-floats"), noinline]]
global f64 v_sub(in f64 x, in f64 y, in f32 z) {
    return x - y * z;
}

[[abi("general-floats"), noinline]]
static f32 g_narrow(in f64 x, in u32 n) {
    return (f32)x + (f32)n;
}

[[abi("vector-floats"), noinline]]
static f32 v_twice(in f32 x) {
    return g_narrow(x * 2.0f32, 1u32) - 1.0f32;
}

// The probe's checks: 0, or the number of the failed one.
[[abi("aapcs64")]] global u32 floating_abi_probe();

global u32 test_main() {
    if (g_scale(h64(3.0), 2.0f32) != 6.0) return 1u32;
    if (v_sub(h64(10.0), 4.0, 0.5f32) != 8.0) return 2u32;
    if (v_twice((f32)h64(1.25)) != 2.5f32) return 3u32;
    const u32 probed = floating_abi_probe();
    if (probed != 0u32) return 10u32 + probed;
    return 0u32;
}
