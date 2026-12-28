// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 scramble(u32 a, u32 b, u32 c, u32 d, u32 n) {
    while (n != 0) {
        u32 next = b + 0x87654321u32;
        b = c ^ d;
        c = a * 3u32 + c;
        d = (d >> 1) ^ a ^ 0xff00ff00u32;
        a = next;
        n -= 1;
    }
    return a ^ b ^ c ^ d;
}

[[noinline]] global u32 bump(u32 x) { return x + 0x40000u32; }
[[noinline]] global i32 extend(const i16 *p) { return p[2]; }
global volatile u32 trips = 71;
global i16 data[3] = {11, 22, -345};

global i32 test_main() {
    if (scramble(0xfedcba98u32, 0x76543210u32, 0x4321u32, 0x12345678u32,
                 trips) != 0xdf707ee5u32) return 1;
    if (bump(trips) != 0x40047u32) return 2;
    if (extend(data) != -345) return 3;
    return 0;
}
