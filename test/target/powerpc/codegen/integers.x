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

#define REL(x, op, k, y) (((x) op (k)) == ((x) op (y)) && ((k) op (x)) == ((y) op (x)))
#define ALL(x, k, y) (REL(x, ==, k, y) && REL(x, !=, k, y) && REL(x, <, k, y) && \
                     REL(x, <=, k, y) && REL(x, >, k, y) && REL(x, >=, k, y))
#define BOUND(k) { \
    volatile i32 y = k; \
    if (!ALL(x, k, y) || !ALL((u32)x, (u32)(k), (u32)y)) return 7; \
}

[[noinline]] global i32 bounds(i32 x) {
    BOUND(0)
    BOUND(32767)
    BOUND(32768)
    BOUND(65535)
    BOUND(65536)
    BOUND(-32767)
    BOUND(-32768)
    BOUND(-65535)
    BOUND(-65536)
    return 0;
}

[[noinline]] global u32 insert(u32 x, u32 y) {
    return (x & 0xff0000ffu32) | (((y >> 3) & 0xffffu32) << 8);
}

[[noinline]] global u32 split_mask(u32 x, u32 y) {
    return (x & 0x5a5a0000u32) | (y & 0xa55au32);
}

[[noinline]] global u64 chain(u64 x, u64 y) {
    if (x < y) return (x + y) - 32768u64;
    if (x == y) return 5u64 - x;
    return (x - y) + 32767u64;
}

[[noinline]] global i64 divrem(i64 x, i64 y) {
    return (x / y) ^ (x % y);
}

[[noinline]] global u64 decimal(u64 x) {
    return x / 10u64 ^ (x % 10u64);
}

[[noinline]] global i64 negative(i64 x) {
    return x / -7i64;
}

global i32 test() {
    if (decimal(0xffffffffffffffffu64) != (1844674407370955161u64 ^ 5u64)) return 17;
    if (decimal(0x100000000u64) != (429496729u64 ^ 6u64)) return 18;
    if (negative(-9223372036854775807i64) != 1317624576693539401i64) return 19;
    if (negative(9223372036854775807i64) != -1317624576693539401i64) return 20;
    if (divrem(-4294967295i64, 13i64) != ((-4294967295i64 / 13i64) ^ (-4294967295i64 % 13i64))) return 14;
    if (divrem(4294967296i64, 7i64) != (613566756i64 ^ 4i64)) return 15;
    if (divrem(17i64, -4294967296i64) != 17i64) return 16;
    if (chain(0xffffffffu64, 0x100000001u64) != 0x1ffff8000u64) return 10;
    if (chain(0x100000007u64, 0x100000007u64) != 0xfffffffefffffffeu64) return 11;
    if (chain(0x200000000u64, 0x100000001u64) != 0x100007ffeu64) return 12;
    if (chain(0x1ffffffffu64, 0x100000001u64) != 0x100007ffdu64) return 13;
    if (insert(0x89abcdefu32, 0x12345678u32) != 0x898acfefu32) return 8;
    if (split_mask(0x12345678u32, 0x89abcdefu32) != 0x1210854au32) return 9;
    i32 edges[5] = {0, 32767, 32768, 65535, 65536};
    for (i32 i = 0; i < 5; i++) {
        for (i32 d = -1; d <= 1; d++) {
            if (bounds(edges[i] + d) || bounds(-edges[i] + d)) return 7;
        }
    }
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
