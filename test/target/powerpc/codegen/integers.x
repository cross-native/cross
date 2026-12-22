// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Three { u8 a; u8 b; u8 c; };
struct Big { u32 field[36]; };

[[noinline]] global struct Three change(struct Three x) {
    x.b = (u8)(x.b + x.c);
    return x;
}

[[noinline]] global struct Big copy(struct Big x) {
    x.field[3] += x.field[35];
    return x;
}

global volatile u64 pair = 0x89abcdef12345678u64;

[[noinline]] global u64 words(i8 a, u16 b, u32 c, u32 d, u32 e, u32 f, u32 g, u64 h, u32 i) {
    return (a < 0 ? h : ~h) + (u64)b + (u64)(c + d + e + f + g + i);
}

[[noinline]] global u32 dispatch(u32 x, u32 y) {
    if (x == 1u32) return y;
    if (x == 2u32) return y + 7u32;
    if (x == 3u32) return y ^ 31u32;
    if (x == 4u32) return y * 3u32;
    if (x == 5u32) return y / 11u32;
    if (x == 6u32) return y >> 3;
    if (x == 7u32) return y & 3u32;
    if (x == 8u32) return ~y;
    if (x == 9u32) return y << 4;
    return 42u32;
}

global i32 test() {
    struct Three a = {3u8, 31u8, 17u8};
    a = change(a);
    if (a.a != 3u8 || a.b != 48u8 || a.c != 17u8) return 1;
    struct Big b = {{0u32}};
    b.field[3] = 5u32;
    b.field[35] = 30u32;
    b = copy(b);
    if (b.field[3] != 35u32 || b.field[35] != 30u32) return 2;
    if (words(-5i8, 17u16, 1u32, 2u32, 3u32, 4u32, 5u32, pair, 6u32) != 0x89abcdef1234569eu64) return 3;
    if (dispatch(0u32, 3u32) != 42u32 || dispatch(10u32, 4u32) != 42u32) return 4;
    if (dispatch(1u32, 3u32) != 3u32 || dispatch(9u32, 4u32) != 64u32) return 5;
    if (dispatch(5u32, 100u32) != 9u32) return 6;
    return 0;
}
