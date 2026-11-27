// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u32 rotate_sum(in u32 x, in u32 y, in u32 count) {
    return $::rotr(x + y, count);
}

[[noinline]]
global i32 quotient_sum(in i32 x, in i32 y) {
    return x / y + x % y;
}

[[noinline]]
global u32 ordered(in f64 x, in f64 y) {
    if (x > y) return 5u32;
    if (!x) return 7u32;
    return 9u32;
}

global u32 test_entry() {
    if (rotate_sum(0x80000000u32, 1u32, 1u32) != 0xc0000000u32) return 1u32;
    if (quotient_sum(-31i32, 7i32) != -7i32) return 2u32;
    if (ordered(3.5f64, 1.0f64) != 5u32 || ordered(-0.0f64, 2.0f64) != 7u32)
        return 3u32;
    return 0u32;
}
