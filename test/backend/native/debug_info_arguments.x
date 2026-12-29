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

// The callee can change the registers that brought x and n.
global f64 other(in f64 x, in i32 n);
global f64 inside(in f64 x, in i32 n) { return other(x, n) + 1.0; }
