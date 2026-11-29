// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 fixed_leaf(in u32 value) {
    stack volatile u32 cells[5623];
    cells[0] = value;
    cells[5622] = value + 1u32;
    return cells[0] + cells[5622];
}

[[noinline]] global u32 fixed_short(in u32 value) {
    stack volatile u32 cells[1157];
    cells[0] = value;
    cells[1156] = value + 2u32;
    return cells[0] + cells[1156];
}

[[noinline]] global u32 fixed_slack(in u32 value) {
    stack volatile u32 cells[768];
    cells[0] = value;
    cells[767] = value + 3u32;
    return cells[0] + cells[767];
}

[[noinline]] global u32 fixed_caller(in u32 value) {
    stack volatile u32 cells[384];
    cells[0] = value;
    cells[383] = value + 4u32;
    u32 result = fixed_slack(value);
    return result + cells[0] + cells[383];
}

[[noinline, abi("aapcs64")]] global u32 tail_argument(
    in u32 a, in u32 b, in u32 c, in u32 d, in u32 e, in u32 f, in u32 g, in u32 h, in u32 i) {
    return a + b + c + d + e + f + g + h + i;
}

[[noinline]] global u32 dynamic_probe(in u32 count) {
    uptr previous = $::stack_address();
    u32 result = 0u32;
    {
        [[aligned(64)]] stack volatile u32 cells[count];
        if ($::stack_address() >= previous || ((uptr)cells & 63uptr) != 0uptr) return 0u32;
        cells[0] = 41u32;
        cells[count - 1u32] = 43u32;
        result = cells[0] + cells[count - 1u32] +
            tail_argument(1u32, 2u32, 3u32, 4u32, 5u32, 6u32, 7u32, 8u32, count);
    }
    if ($::stack_address() != previous) return 0u32;
    return result;
}

global u32 test_main() {
    if (fixed_leaf(7u32) != 15u32 || fixed_short(4u32) != 10u32) return 1u32;
    if (dynamic_probe(3075u32) != 3195u32) return 2u32;
    if (fixed_caller(7u32) != 35u32) return 3u32;
    return 0u32;
}
