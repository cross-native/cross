// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A narrow result leaves the first MFLO next to the branch. The second
// multiply can fill the branch slot and must execute on the edge to its MFLO.
[[noinline]]
global u32 choose_product(in u32 flag, in u32 x, in u32 y) {
    i8 low = (i8)(x * y);
    u32 selected;
    if (flag == 0 && x < y) {
        selected = y ^ 43u32;
    } else {
        selected = x - x * x;
    }
    return selected ^ (u32)low;
}

global u32 test_entry() {
    if (choose_product(1u32, 3u32, 5u32) != 0xfffffff5u32) return 1u32;
    if (choose_product(0u32, 3u32, 5u32) != 0x21u32) return 2u32;
    if (choose_product(0u32, 5u32, 3u32) != 0xffffffe3u32) return 3u32;
    if (choose_product(1u32, 3u32, 65u32) != 0x39u32) return 4u32;
    return 0u32;
}
