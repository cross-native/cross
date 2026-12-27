// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 step(u32 x, const u32 *p) {
    u32 n = x + 9;
    switch (*p & 7u32) {
    case 0: return n | 1u32;
    case 1: return n + x;
    case 2: return n * x;
    case 3: return n & x;
    case 4: return n ^ x;
    case 5: return n >> 2;
    case 6: return n * n;
    default: return n / 5u32;
    }
}

global i32 test() {
    u32 answers[8] = { 13, 17, 52, 4, 9, 3, 169, 2 };
    for (u32 i = 0; i < 8; ++i) {
        if (step(4, &i) != answers[i]) return 1;
    }
    return 0;
}
