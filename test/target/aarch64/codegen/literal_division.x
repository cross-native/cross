// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../../../middle/division_by_constant.x"

// The divisor is defined outside the loop and used by both / and %.
[[noinline, runtime_only]]
global u32 digits(in u32 value) {
    u32 radix = 10u32;
    u32 sum = 0u32;
    while (value != 0u32) {
        sum += value % radix;
        value /= radix;
    }
    return sum;
}

global i32 test_main() {
    if (digits(4294967295u32) != 57u32) return 1;
    return division_entry() == 0 ? 0 : 2;
}
