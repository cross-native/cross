// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 up(u32 h, u32 n) {
    for (u32 i = 0; i < n; ++i) h ^= h << 3;
    return h;
}

[[noinline]] global u32 mask(u32 a, u32 b) {
    u32 r = a & b;
    if (!r) return 31;
    return r + 2;
}

[[noinline]] global u64 carry(u32 a, u32 b, u64 x, u64 y) {
    u32 r = a - b;
    u64 s = x + y;
    if (!r) return s * 3;
    return s + r;
}

global volatile u32 initial = 7;

global i32 test_main() {
    if (up(initial, 0) != 7 || up(initial, 4) != (7 ^ (7 << 12))) return 1;
    if (mask(8, initial) != 31 || mask(initial, 5) != 7) return 2;
    if (carry(initial, 7, 0xffffffffu64, 3) != 0x300000006u64) return 3;
    return carry(initial, 1, 4, 1) != 11;
}
