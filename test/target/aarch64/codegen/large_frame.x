// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, abi("aapcs64")]] global u32 large_fixed(
    in u32 a, in u32 b, in u32 c, in u32 d, in u32 e, in u32 f, in u32 g, in u32 h, in u32 i) {
    stack volatile u32 cells[4195341];
    cells[0] = a;
    cells[4195340] = i;
    return cells[0] + cells[4195340] + b + c + d + e + f + g + h;
}

[[noinline]] global u32 large_dynamic(in u32 count) {
    stack volatile u32 fixed[4195341];
    stack volatile u32 small[2];
    small[0] = count;
    fixed[0] = 13u32;
    uptr previous = $::stack_address();
    u32 sum = 0u32;
    {
        stack volatile u32 cells[count];
        cells[0] = 17u32;
        fixed[4195340] = 23u32;
        sum = fixed[0] + cells[0];
    }
    if ($::stack_address() != previous) return 0u32;
    if (small[0] != count) return 0u32;
    return sum + fixed[4195340];
}

global u32 test_main() {
    uptr before = $::stack_address();
    if (large_fixed(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, 9u32) != 45u32) return 1u32;
    if (large_dynamic(1229u32) != 53u32) return 2u32;
    return $::stack_address() != before;
}
