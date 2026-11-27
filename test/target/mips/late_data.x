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

global u32 test_entry() {
    if (rotate_sum(0x80000000u32, 1u32, 1u32) != 0xc0000000u32) return 1u32;
    if (quotient_sum(-31i32, 7i32) != -7i32) return 2u32;
    return 0u32;
}
