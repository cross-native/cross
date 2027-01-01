// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A value and its wider copy share a register. The calls of the first loop
// restore the narrow one, those of the second loop the wide one.

struct pair { i64 x; i64 y; };
global u8 bytes[16] = { 9, 8, 7, 6, 5, 4 };
global u16 halves[8];
global u32 words[16] = { 3, 1, 4, 1, 5, 9 };
global u16 table[3][5];
global struct pair pairs[3][2] = { { { 3, 1 }, { 5, 2 } }, { { 7, 1 }, { 9, 3 } }, { { 2, 4 }, { 6, 5 } } };
global i64 steps[8] = { 1, 6, 2, 7, 3, 13 };
static u8 start = 37;

[[noinline]] static u32 again(u32 n, u32 x, i64 y) {
    if (n == 0) return x;
    return again(n - 1, x + (u32)y, y);
}
[[noinline]] static u32 mix(u32 at, u32 x) { return at * 31 + (x ^ 5); }

[[abi("aapcs64"), noinline]] global u32 run(u32 a, u32 b, u32 c) {
    u16 held = start;
    for (u32 i = 1; i != 32; i++) {
        c += mix(held ^ i, i - 9);
    }
    for (i16 k = 1; k <= 3; k++) {
        u64 passes = 0;
        while (passes != 6) {
            switch ((i32)c) {
            case 5:
                table[k - 1][4] = (u16)((u64)pairs[k - 1][1].y - c + held);
            case -1:
                halves[3] = (u16)((table[1][k + 1] > held ? table[1][k + 1] : held) * (u64)pairs[k - 1][0].y);
            }
            u32 end = (u32)(pairs[k - 1][1].y & 3) + 2;
            for (u32 i = 2; i < end; i++) {
                halves[5] = (bytes[i] ^ words[i]);
            }
            passes += 3;
        }
        b += again(1, bytes[5 - k], steps[k * 2 - 1] & 5);
    }
    return a ^ b ^ c ^ held;
}
[[abi("aapcs64"), noinline]] global u32 set_start(u32 a, u32 b) {
    u32 v = mix((u32)(steps[2] + halves[3]), ~b);
    start = (u8)a;
    return v;
}

global i32 test_main() {
    u32 c = 0, b = 2;
    for (u32 i = 1; i != 32; i++) c += (41 ^ i) * 31 + ((i - 9) ^ 5);
    for (u32 k = 1; k <= 3; k++) b += bytes[5 - k] + (u32)(steps[k * 2 - 1] & 5);
    set_start(41, 0);
    return run(1, 2, 0) != (1 ^ b ^ c ^ 41) || halves[5] != (bytes[2] ^ words[2]);
}
