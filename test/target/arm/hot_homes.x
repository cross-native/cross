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
[[noinline]] global u64 roll(u64 x, u64 n) {
    return (x << n) | (x >> (64u64 - n));
}
[[noinline]] global void neighbors(volatile u32 *dest) {
    dest[0] = 0x12345678u32;
    dest[1] = 0x1234567bu32;
    dest[2] = 0x12345675u32;
}
global volatile u32 results[3];
global volatile u32 trips = 71;
global i16 data[3] = {11, 22, -345};

global i32 test_main() {
    if (scramble(0xfedcba98u32, 0x76543210u32, 0x4321u32, 0x12345678u32,
                 trips) != 0xdf707ee5u32) return 1;
    if (bump(trips) != 0x40047u32) return 2;
    if (extend(data) != -345) return 3;
    u64 x = 0x87654321fedcba98u64;
    if (roll(x, 31u64) != 0xff6e5d4c43b2a190u64) return 4;
    if (roll(x, 32u64) != 0xfedcba9887654321u64) return 5;
    if (roll(x, 33u64) != 0xfdb975310eca8643u64) return 6;
    if (roll(x, 63u64) != 0x43b2a190ff6e5d4cu64) return 7;
    neighbors(results);
    if (results[0] != 0x12345678u32 || results[1] != 0x1234567bu32 ||
        results[2] != 0x12345675u32) return 8;
    return 0;
}
