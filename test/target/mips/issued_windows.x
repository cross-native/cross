// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 cells[3];

[[noinline]]
global u32 next_sum(in u32 *p, in u32 choose) {
    u32 a;
    u32 b;
    $::_lw(a, p[0]);
    if (choose) {
        $::_lw(b, p[1]);
    } else {
        $::_lw(b, p[2]);
    }
    return a + b;
}

[[noinline]]
global f32 products(in f32 a, in f32 b, in f32 c) {
    return (a * b) * c;
}

[[noinline]]
global u32 scaled_remainder(in u32 dividend, in u32 divisor) {
    return (dividend % divisor) * 0x13579bdfu32 + dividend / divisor;
}

[[noinline]]
global f64 difference(in u32 direction, in f64 first, in f64 second) {
    if (direction) return first - second;
    return second - first;
}

global u32 test_entry() {
    cells[0] = 13u32;
    cells[1] = 17u32;
    cells[2] = 29u32;
    if (next_sum(&cells[0], 1u32) != 30u32 ||
        next_sum(&cells[0], 0u32) != 42u32) return 1u32;
    if (products(1.5f32, 4.0f32, -3.0f32) != -18.0f32) return 2u32;
    if (scaled_remainder(53u32, 10u32) != 0x3a06d3a2u32) return 3u32;
    if (difference(1u32, 8.5f64, 3.25f64) != 5.25f64 ||
        difference(0u32, 8.5f64, 3.25f64) != -5.25f64) return 4u32;
    return 0u32;
}
