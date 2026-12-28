// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 grouped(u8 op, u32 y) {
    switch (op) {
    case 0: return y * 9;
    case 1: return y + 70;
    case 2: return y - 3;
    case 3:
    case 4: return y ^ 6;
    case 5: return y | 7;
    case 6: return y & 11;
    case 7: return y % 13;
    case 8: return y / 7;
    case 9: return y << 3;
    case 10: return y * 5;
    case 11: return y + 88;
    case 12: return y >> 4;
    case 13: return y - 6;
    default: return 0;
    }
}

[[noinline, link_name("step")]] static u32 step(u32 value, u32 factor) {
    return (value ^ (factor * 17 + 1)) + value;
}

[[noinline]] global u32 repeat_step(u32 y, u32 n, u32 k) {
    y = step(y, k);
    do { y = step(y, 9); } while (--n);
    return y;
}

global i32 test_entry() {
    u32 expected[15] = {333, 107, 34, 35, 35, 39, 1, 11, 5, 296, 185, 125, 2, 31, 0};
    for (u32 i = 0; i < 15; ++i) {
        if (grouped((u8)i, 37) != expected[i]) return 1;
    }
    return repeat_step(37, 4, 3) != 1690;
}
