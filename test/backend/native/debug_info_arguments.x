// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Every parameter has its last use before the return.
[[noinline]]
global i32 many(in u32 a, in u64 b, in u8 c, in f64 d, in i32 e, in i32 f,
                in i32 g, in i32 h, in i32 i, in i32 j, in i16 k) {
    i32 total = (i32)a + (i32)b;
    total += (i32)c + e;
    total += f * g + (i32)d;
    total -= h + i;
    total += j + k;
    return total;
}

// A sibling call puts its arguments where this function's own are.
global i32 relay(in u32 a, in u64 b, in u8 c, in f64 d, in i32 e, in i32 f,
                 in i32 g, in i32 h, in i32 i, in i32 j, in i16 k) {
    return many(a + 1u32, b, c, d, f, e, h, g, j, i, (i16)(k + 1i16));
}

// Each local stays in registers up to its last use, also where the
// instructions of several of them mix.
global f64 steps(in f64 x, in f32 y) {
    f64 twice = x * 2.0;
    f32 next = y + 1.0f32;
    f64 sum = twice + x;
    f64 area = sum * twice;
    f64 rest = area - sum;
    return rest + (f64)next + twice * area;
}

// A single takes half of the register that held `twice`.
global f32 halves(in f64 a, in f32 b) {
    f64 twice = a + a;
    f64 rest = twice - a;
    f32 square = b * b;
    f32 sum = b + square;
    return (f32)rest + b + square + sum;
}

// The result takes the register of `a` before a constant of two words.
global u32 marked(in u32 a, in u32 b) {
    u32 mixed = a * b + b;
    return mixed ^ 0x40000000;
}

// The callee can change the registers that brought x and n.
global f64 other(in f64 x, in i32 n);
global f64 inside(in f64 x, in i32 n) { return other(x, n) + 1.0; }
