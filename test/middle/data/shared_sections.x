// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A named section has the flags that all of its objects need together, in
// whatever order they come.
[[section(".mixed")]] global const u32 mixed_constant = 5;
[[section(".mixed")]] global u32 mixed_zero[3];
[[section(".mixed")]] global u32 mixed_value = 7;
[[section(".empty")]] global u32 empty_first;
[[section(".empty")]] global u32 empty_second[5];
[[section(".fixed")]] global const u32 fixed_first = 11;
[[section(".fixed")]] global const u32 fixed_second = 0;

[[noinline]] static u32 total(in const u32* values, in u32 count) {
    u32 result = 0;
    for (u32 index = 0; index < count; index++) result += values[index];
    return result;
}

global i32 shared_section_entry() {
    if (total(mixed_zero, 3) != 0 || total(empty_second, 5) != 0) return 1;
    if (total(&mixed_constant, 1) != 5 || total(&mixed_value, 1) != 7) return 2;
    if (total(&fixed_first, 1) != 11 || total(&fixed_second, 1) != 0) return 3;
    for (u32 index = 0; index < 3; index++) mixed_zero[index] = index + 1;
    empty_first = 4;
    empty_second[4] = 9;
    mixed_value += 1;
    if (total(mixed_zero, 3) != 6 || total(&empty_first, 1) != 4) return 4;
    if (total(empty_second, 5) != 9 || total(&mixed_value, 1) != 8) return 5;
    return 0;
}
