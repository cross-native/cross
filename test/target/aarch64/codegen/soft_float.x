// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 sum(in f32 x, in f32 y) { return x + y; }
[[noinline]] global f64 difference(in f64 x, in f64 y) { return x - y; }
[[noinline]] global f32 product(in f32 x, in f32 y) { return x * y; }
[[noinline]] global f64 quotient(in f64 x, in f64 y) { return x / y; }
[[noinline]] global f32 narrow(in f64 x) { return x; }
[[noinline]] global f64 widen(in f32 x) { return x; }
[[noinline]] global bool less(in f32 x, in f32 y) { return x < y; }
[[noinline]] global i64 to_int(in f64 x) { return x; }
[[noinline]] global f64 from_int(in u64 x) { return x; }
// Exhaust the integer bank with 25 words. "split" straddles the last
// register and the stack, and "stacked" travels wholly on the stack.
[[abi("x"), noinline]] global f128 quad_arguments(
        in f128 a0, in f128 a1, in f128 a2, in f128 a3, in f128 a4, in f128 a5,
        in f128 a6, in f128 a7, in f128 a8, in f128 a9, in f128 a10, in f128 a11,
        in u64 selector, in f128 split, in f128 stacked) {
    if (a0 != 1.0f128 || a11 != 1.0f128) return 0.0f128;
    return selector == 0 ? split : stacked;
}

global volatile f128 quad_cell;
[[noinline]] static f128 quad_roundtrip(in volatile f128 *slot, in f128 x) {
    *slot = x;
    return *slot;
}

global i32 test_main() {
    if (sum(1.0f32, 0x1p-24f32) != 1.0f32) return 1;
    if (difference(0x1p-1022f64, 0x0.fffffffffffffp-1022f64) != 0x1p-1074f64) return 2;
    if (product(0x3p-149f32, 0.5f32) != 0x2p-149f32) return 3;
    if (quotient(1.0f64, 3.0f64) != 0x1.5555555555555p-2f64) return 4;
    if (widen(-0x1p-149f32) != -0x1p-149f64 || narrow(0x1.000001p0f64) != 1.0f32) return 5;
    if (less(-0.0f32, 0.0f32) || !less(-1.0f32, 0.0f32)) return 6;
    if (from_int(18446744073709551615u64) != 0x1p64f64 || to_int(-127.75f64) != -127i64) return 7;
    if (from_int(0u64) != 0.0f64) return 8;
    const f128 one = 1.0f128;
    const f128 a = 0x1.0123456789abcdeffedcba987654p0f128;
    const f128 b = 0x1.123456789abcdef0123456789abcp0f128;
    if (quad_arguments(one, one, one, one, one, one, one, one, one, one, one, one,
                       0u64, a, b) != a) return 9;
    if (quad_arguments(one, one, one, one, one, one, one, one, one, one, one, one,
                       1u64, a, b) != b) return 10;
    if (quad_roundtrip(&quad_cell, b) != b || quad_cell != b) return 11;
    return 0;
}
