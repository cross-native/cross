// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The GCC unit for o32_narrow.x. GCC extends a char or short argument or
// result to a word by its type and relies on that when it receives one.

typedef signed char i8;
typedef unsigned char u8;
typedef short i16;
typedef unsigned short u16;

int c_take_i8(i8 x) { return x; }
int c_take_i16(i16 x) { return x; }
unsigned c_take_u8(u8 x) { return x; }
unsigned c_take_u16(u16 x) { return x; }
int c_take_i8_fifth(int a, int b, int c, int d, i8 e) { return e + a + b + c + d; }
i8 c_ret_i8(unsigned a) { return (i8)a; }
i16 c_ret_i16(unsigned a) { return (i16)a; }

i8 cross_ret_i8(unsigned a, unsigned b);
i16 cross_ret_i16(unsigned a, unsigned b);
u8 cross_ret_u8(unsigned a, unsigned b);
int cross_take_i8(i8 x);
int cross_take_i16(i16 x);
int cross_take_i8_fifth(int a, int b, int c, int d, i8 e);

extern unsigned seed;

unsigned c_calls_cross(void) {
    unsigned s = seed;
    if (cross_ret_i8(s, 1) != -128) return 1;
    if (cross_ret_i16(s << 9, 0) != -512) return 2;
    if (cross_ret_u8(s, 0x80) != 255) return 3;
    if (cross_take_i8((i8)(s + 1)) != -128) return 4;
    if (cross_take_i16((i16)(s << 9)) != -511) return 5;
    if (cross_take_i8_fifth(1, 2, 3, 4, (i8)(s + 1)) != -118) return 6;
    return 0;
}
