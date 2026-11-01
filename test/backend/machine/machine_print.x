// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u32 machine_print_widen(in i8 value) {
    return (u32)(i32)value;
}

[[noinline]]
global i32 machine_print_sum(in const i32 *values, in u32 count) {
    i32 total = 0;
    for (u32 index = 0; index < count; index += 1) total += values[index];
    return total;
}
