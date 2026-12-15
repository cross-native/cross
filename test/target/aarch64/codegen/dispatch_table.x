// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 take(u32 x);
[[noinline, runtime_only]]
global u32 loop(const u32 *p, u32 x) {
    for (;;) {
        u32 op = *p++;
        switch (op) {
        case 0: return x;
        case 1: x += 11u32; break;
        case 2: x *= 3u32; break;
        case 3: x ^= 2u32; break;
        case 4: ++x; break;
        case 5: x &= 15u32; break;
        case 6: x >>= 2; break;
        case 7: x <<= 1; break;
        case 8: x = take(x); break;
        case 9: x -= 5u32; break;
        }
    }
}

global u32 test_main() {
    u32 codes[12] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 17, 8, 0};
    return loop(codes, 1) == 17u32 ? 0u32 : 1u32;
}
