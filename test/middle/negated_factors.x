// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Negations that a product, quotient, sum, or difference absorbs. Zeros
// keep the signs that the written operations give them.
struct Pair { f32 x, y; };

// A rotation by the negated angle.
[[noinline]] global struct Pair rotate(in f32 x, in f32 y, in f32 sine, in f32 cosine) {
    const f32 back = -sine;
    return (struct Pair){ .x = x * cosine + back * y, .y = y * cosine - back * x };
}
[[noinline]] global f64 ratio(in f64 a, in f64 b, in f64 c) { return a - -b / c; }
[[noinline]] global f32 square(in f32 a, in f32 b) { return -a * -b; }
[[noinline]] global f32 left(in f32 a, in f32 b, in f32 c) { return -a * b + c; }
[[noinline]] global f32 plain(in f32 a, in f32 b) { return a + -b; }

// The product is read twice, so its negation stays.
[[noinline]] global f32 shared(in f32 a, in f32 b, in f32 c, out f32 product) {
    product = -a * b;
    return c + product;
}
// A difference with a negated minuend keeps it: -a - b is not b - a.
[[noinline]] global f32 minuend(in f32 a, in f32 b) { return -a - b; }

static i32 sign(in f32 x) { return $::copysign(1.0f32, x) < 0.0f32; }

global i32 test_entry() {
    const struct Pair p = rotate(3.0f32, 4.0f32, 0.5f32, 2.0f32);
    if (p.x != 4.0f32 || p.y != 9.5f32) return 1;
    if (ratio(1.0f64, 3.0f64, 4.0f64) != 1.75f64) return 2;
    if (square(2.0f32, -3.0f32) != -6.0f32 || left(2.0f32, 3.0f32, 10.0f32) != 4.0f32) return 3;
    f32 product;
    if (shared(2.0f32, 5.0f32, 1.0f32, product) != -9.0f32 || product != -10.0f32) return 4;
    if (minuend(2.0f32, 5.0f32) != -7.0f32 || plain(2.0f32, 5.0f32) != -3.0f32) return 5;
    // x + -x is +0, as is -0 + 0; -0 + -0 and 0 * -1 are -0.
    if (sign(plain(1.5f32, 1.5f32)) || sign(plain(-0.0f32, 0.0f32)) != 1 || sign(plain(0.0f32, 0.0f32))) return 6;
    if (sign(square(0.0f32, 1.0f32)) || sign(square(-0.0f32, 1.0f32)) != 1) return 7;
    if (sign(left(0.0f32, 1.0f32, -0.0f32)) != 1 || sign(left(0.0f32, 1.0f32, 0.0f32))) return 8;
    if (sign(minuend(0.0f32, 0.0f32)) != 1 || sign(minuend(-0.0f32, 0.0f32))) return 9;
    return 0;
}
global i32 test_main() { return test_entry(); }
