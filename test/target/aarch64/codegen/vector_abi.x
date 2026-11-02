// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Vectors under the ABIs of vector_abi.xm: in v20, v21, and v9, whose low
// half calls preserve, with results in v30; and in general registers, a
// 128-bit vector as two 64-bit pieces. Each function is called directly and
// through a pointer, and also under the Cross ABI x. test_main returns 0,
// or the number of the failed check.

typedef u32 u32x4 [[vector_size(16)]];
typedef u32 u32x2 [[vector_size(8)]];
typedef f64 f64x2 [[vector_size(16)]];
typedef u16 u16x8 [[vector_size(16)]];

volatile u32 v_base = 3u32;

[[abi("vector-registers"), noinline]]
static u32x4 in_registers(in u32x4 a, in u32x2 b, in u32x4 c, in u32 d) {
    u32x4 wide = b[1];
    wide[0] = b[0];
    return a * (u32x4)d + wide + c;
}

[[abi("vector-registers"), noinline]]
static f64x2 keep_low(in f64x2 a, in f64x2 b, in f64x2 c) {
    // c arrives in v9, whose low half the caller keeps.
    return a - b * c;
}

[[abi("vector-pieces"), noinline]]
static u32x4 in_pieces(in u32x4 a, in u32x2 b, in u16x8 c) {
    u32x4 r = a + (u32x4)b[1];
    r[2] = r[2] + (u32)c[7];
    return r;
}

[[abi("vector-pieces"), noinline]]
static u32x2 short_pieces(in u32x2 a, in u32x2 b) { return a * b; }

[[noinline]] static u32x4 under_x(in u32x4 a, in u32x2 b) { return a + (u32x4)b[0]; }

[[abi("vector-registers")]] typedef u32x4 (*registers_fn)(in u32x4 a, in u32x2 b, in u32x4 c, in u32 d);
[[abi("vector-pieces")]] typedef u32x4 (*pieces_fn)(in u32x4 a, in u32x2 b, in u16x8 c);

global volatile registers_fn v_registers = in_registers;
global volatile pieces_fn v_pieces = in_pieces;

global i32 test_main() {
    const u32 base = v_base;
    u32x4 a;
    for (u32 i = 0u32; i < 4u32; ++i) a[i] = base + i;
    u32x2 b = (u32x2)10u32;
    b[1] = 20u32;
    const u32x4 c = (u32x4)(base * 100u32);
    const u32x4 direct = in_registers(a, b, c, 2u32);
    if (direct[0] != 6u32 + 10u32 + 300u32 || direct[3] != 12u32 + 20u32 + 300u32) return 1;
    const registers_fn r = v_registers;
    const u32x4 indirect = r(a, b, c, 3u32);
    if (indirect[1] != 12u32 + 20u32 + 300u32) return 2;
    f64x2 x = (f64x2)(f64)base;
    x[1] = 10.0f64;
    const f64x2 kept = keep_low(x, (f64x2)2.0f64, (f64x2)0.5f64);
    if (kept[0] != 2.0f64 || kept[1] != 9.0f64) return 3;
    u16x8 h = (u16x8)1u16;
    h[7] = 1000u16;
    const u32x4 pieces = in_pieces(a, b, h);
    if (pieces[0] != base + 20u32 || pieces[2] != base + 2u32 + 20u32 + 1000u32) return 4;
    const pieces_fn p = v_pieces;
    const u32x4 through = p(a, b, h);
    if (through[3] != base + 3u32 + 20u32 || through[2] != pieces[2]) return 5;
    const u32x2 product = short_pieces(b, (u32x2)base);
    if (product[0] != 30u32 || product[1] != 60u32) return 6;
    const u32x4 x_result = under_x(a, b);
    if (x_result[2] != base + 2u32 + 10u32) return 7;
    return 0;
}
