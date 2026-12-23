// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Sign operations whose operand cannot be a NaN or a denormal where invalid
// operations and denormal operands trap and denormal results are flushed:
// the arithmetic NEG.fmt and ABS.fmt of a legacy MIPS FPU serve them there.
// The comments name what each function shows under such an environment.
struct Vector { f32 x, y, z; };

// The result of arithmetic.
[[noinline]] global f32 difference(in f32 a, in f32 b) { return -(a - b); }
[[noinline]] global f64 distance(in f64 a, in f64 b) { return $::fabs(a - b); }
[[noinline]] global f32 converted(in i32 n) { return -(f32)n; }

// A value that a relational comparison has read.
[[noinline]] global f32 magnitude(in const struct Vector *v) {
    f32 x = v->x;
    if (x < 0.0f32) x = -x;
    return x;
}
[[noinline]] global i32 outside(in const struct Vector *v, in f32 limit) {
    if (v->x > limit) return 1;
    if (v->x < -limit) return 2;
    return 0;
}

// Any value: read only by an equality comparison, compared after the sign
// operation or on another path, or never.
[[noinline]] global f32 equal(in const f32 *p) { return *p == 1.0f32 ? 2.0f32 : -*p; }
[[noinline]] global f32 other(in const f32 *p, in i32 test, inout i32 count) {
    if (test) count += *p < 4.0f32;
    return -*p;
}
[[noinline]] global f32 loaded(in const f32 *p) { return -*p; }

// An environment whose traps the program may handle keeps the sign bit.
[[noinline, fp_exceptions(maytrap)]] global f32 handled(in f32 a, in f32 b) { return -(a * b); }

global i32 test_entry() {
    if (difference(3.0f32, 5.0f32) != 2.0f32 ||
        $::copysign(1.0f32, difference(5.0f32, 5.0f32)) != -1.0f32) return 1;
    if (distance(1.5f64, 4.0f64) != 2.5f64 ||
        $::copysign(1.0f64, distance(4.0f64, 4.0f64)) != 1.0f64) return 2;
    if (converted(7) != -7.0f32 || converted(-3) != 3.0f32) return 3;
    const struct Vector v = { -6.0f32, 1.0f32, 2.0f32 }, w = { 5.0f32, 1.0f32, 2.0f32 };
    if (magnitude(&v) != 6.0f32 || magnitude(&w) != 5.0f32) return 4;
    if (outside(&v, 5.5f32) != 2 || outside(&w, 4.0f32) != 1 || outside(&v, 6.0f32) != 0) return 5;
    const f32 one = 1.0f32, two = 2.0f32;
    if (equal(&one) != 2.0f32 || equal(&two) != -2.0f32 || loaded(&two) != -2.0f32) return 6;
    i32 count = 0;
    if (other(&two, 1, count) != -2.0f32 || other(&one, 0, count) != -1.0f32 || count != 1) return 7;
    if (handled(2.0f32, 3.0f32) != -6.0f32) return 8;
    return 0;
}
global i32 test_main() { return test_entry(); }
