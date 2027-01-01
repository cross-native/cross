// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

$::static_assert($::alignof(f128) == 16 && $::alignof(i128) == 16, "quad alignment");

global volatile f32 x = 1.25f32;
global volatile f64 y = 2.5f64;
global volatile f128 z = 0x1.0000000000000000000000000001p0f128;

[[noinline]] global f128 mix(f32 a, f64 b, f128 c) {
    return (f128)a * (f128)b + c;
}

[[noinline]] global f128 product(f128 a, f128 b) { return a * b; }
[[noinline]] global f128 square_plus(f128 a, f128 b) { return a * a + b; }

static const f128 c1 = 0.5f128;
static const f128 c2 = 0.25f128;
[[noinline]] global f128 polynomial(f128 a) { return c2 + a * (c1 + a * a); }

global i32 test_main() {
    if (polynomial(2.0f128) != 9.25f128) return 7;
    if (product(z, 2.0f128) != 0x1.0000000000000000000000000001p1f128) return 5;
    if (square_plus(2.0f128, (f128)y) != 6.5f128) return 6;
    if (mix(x, y, z) != 4.125f128) return 1;
    if (z - 1.0f128 != 0x1p-112f128) return 2;
    if (y / (f64)x != 2.0f64) return 3;
    if (x + x != (f32)y) return 4;
    return (i64)(z * (f128)y) != 2i64;
}
