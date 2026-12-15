// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 sparse(u32 n, u32 x) {
    switch (n) {
    case 0: return x + 1u32;
    case 1: return x * 3u32;
    case 4: return x ^ 7u32;
    case 5: return x - 9u32;
    case 8: return x << 2;
    case 9: return x >> 3;
    case 12: return x | 64u32;
    case 13: return x & 255u32;
    case 16: return ~x;
    default: return 0u32;
    }
}

global u32 test_main() {
    u32 expected[17] = {17, 48, 0, 0, 23, 7, 0, 0, 64, 2, 0, 0, 80, 16, 0, 0, ~16u32};
    for (u32 i = 0; i < 17u32; ++i)
        if (sparse(i, 16) != expected[i]) return 1u32;
    return sparse(0xffffffffu32, 16);
}
