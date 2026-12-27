// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The first inner iteration zeros the product. The unused select still
// needs a signed operand if the outer counter becomes a remaining count.
[[noinline]] global u32 product(u32 flag, u32 value, u8 other) {
    for (i32 i = 0; i != 6; ++i)
        for (u32 k = 0; k < 5; ++k)
            value *= (flag == 0 ? i : other) * k;
    return value;
}

global i32 test_main() {
    return product(1, 3, 2) != 0;
}
