// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C side of narrow_promotion.x, compiled by Clang, whose callees rely on
// a caller extending char and short arguments to 32 bits. main returns 0, or
// the number of the failed check.

typedef signed char i8;
typedef unsigned char u8;
typedef short i16;
typedef unsigned short u16;
typedef long long i64;

i64 c_i8(i8 x) { return x; }
i64 c_u8(u8 x) { return x; }
i64 c_i16(i16 x) { return x; }
i64 c_u16(u16 x) { return x; }
i64 c_bool(_Bool x) { return x; }

void c_fill(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f, i64 g, i64 h, i64 i, i64 j) {}

// Cross places x and y beside a manual endpoint as sysv_abi does, extended
// to their 32-bit carriers, which read as int and unsigned.
i64 c_manual(unsigned fixed, int x, i64 c, i64 d, i64 e, i64 f, unsigned y) {
    return (i64)x * 65536 + y;
}

// Cross passes an i8, u8, i16, and u16 in each half, whose 32-bit carriers
// read as int and unsigned.
int c_carriers(int a, unsigned b, int c, unsigned d, i64 round, i64 f, int g, unsigned h,
               int i, unsigned j) {
    static const int expected[2][4] = {{0x55, 0xab, 0x6834, 0xffff},
                                       {-128, 0x80, -32767, 0x8000}};
    const int *values = expected[round];
    if (a != values[0] || b != (unsigned)values[1] || c != values[2] ||
        d != (unsigned)values[3]) {
        return 1;
    }
    if (g != values[0] || h != (unsigned)values[1] || i != values[2] ||
        j != (unsigned)values[3]) {
        return 2;
    }
    return 0;
}

int cross_checks(void);
i64 cross_mix(i8 a, u8 b, i16 c, u16 d, i64 e, i64 f, i8 g, u8 h, i16 i, u16 j);
i8 cross_i8(unsigned v);
u8 cross_u8(unsigned v);
i16 cross_i16(unsigned v);
u16 cross_u16(unsigned v);
i64 cross_forward(unsigned v);
int cross_sum32(i8 a, u8 b, i16 c, u16 d);
i64 cross_relay(i8 x);
// The "promoted" ABI places these as sysv does and extends their results.
int promoted_i8(unsigned v);
unsigned promoted_u8(unsigned v);
int promoted_i16(unsigned v);
unsigned promoted_u16(unsigned v);

static i64 c_mix(i8 a, u8 b, i16 c, u16 d, i64 e, i64 f, i8 g, u8 h, i16 i, u16 j) {
    return a + b * 3LL + c * 5LL + d * 7LL + e * 11 + f * 13 + g * 17LL + h * 19LL +
           i * 23LL + j * 29LL;
}

// The bits above the narrow values that main passes.
volatile unsigned c_noise = 0x12340000u;

i64 mixed_extended(unsigned value);
i64 c_extended(unsigned fixed, i64 value) { return fixed == 9 ? value : 0; }

int main(void) {
    if (mixed_extended(c_noise + 0x80u) != -128) return 29;
    const int status = cross_checks();
    if (status != 0) return status;
    const unsigned n = c_noise;
    if (cross_mix((i8)(n + 0x80), (u8)(n + 0xab), (i16)(n + 0x8001), (u16)(n + 0xffff), 5, -7,
                  (i8)(n + 0xfe), (u8)(n + 0x80), (i16)(n + 0xfed4), (u16)(n + 0x8000)) !=
        c_mix(-128, 0xab, -32767, 0xffff, 5, -7, -2, 0x80, -300, 0x8000)) {
        return 20;
    }
    if (cross_i8(n + 0x80) != -128 || cross_u8(n + 0xab) != 0xab ||
        cross_i16(n + 0x8001) != -32767 || cross_u16(n + 0xffff) != 0xffff) {
        return 21;
    }
    if (cross_forward(n + 0x7f) != -128) return 22;
    if (cross_sum32((i8)(n + 0x80), (u8)(n + 0xab), (i16)(n + 0x8001), (u16)(n + 0xffff)) !=
        -128 + 0xab * 3 + -32767 * 5 + 0xffff * 7) {
        return 27;
    }
    if (cross_relay((i8)(n + 0xfe)) != -2) return 28;
    if (promoted_i8(n + 0x80) != -128) return 23;
    if (promoted_u8(n + 0xab) != 0xab) return 24;
    if (promoted_i16(n + 0x8001) != -32767) return 25;
    if (promoted_u16(n + 0xffff) != 0xffff) return 26;
    return 0;
}
