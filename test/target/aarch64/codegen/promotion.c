// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C side of promotion.x, compiled by Clang under aapcs64, which places
// an int as the "promoted" ABI places a narrower integer's carrier.

typedef long long i64;

void c_fill(i64 a, i64 b, i64 c, i64 d, i64 e, i64 f, i64 g, i64 h, i64 i, i64 j, i64 k,
            i64 l) {}

// Cross passes an i8, u8, i16, and u16 in registers and again on the stack.
int c_carriers(int a, unsigned b, int c, unsigned d, unsigned round, unsigned e, unsigned f,
               unsigned unused, int g, unsigned h, int i, unsigned j) {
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

int promoted_i8(unsigned v);
unsigned promoted_u8(unsigned v);
int promoted_i16(unsigned v);
unsigned promoted_u16(unsigned v);

// The bits above the narrow values that c_checks passes.
volatile unsigned c_noise = 0x12340000u;

int c_checks(void) {
    const unsigned n = c_noise;
    if (promoted_i8(n + 0x80) != -128) return 1;
    if (promoted_u8(n + 0xab) != 0xab) return 2;
    if (promoted_i16(n + 0x8001) != -32767) return 3;
    if (promoted_u16(n + 0xffff) != 0xffff) return 4;
    return 0;
}
