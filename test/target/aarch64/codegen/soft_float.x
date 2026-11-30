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
global i32 test_main() {
    if (sum(1.0f32, 0x1p-24f32) != 1.0f32) return 1;
    if (difference(0x1p-1022f64, 0x0.fffffffffffffp-1022f64) != 0x1p-1074f64) return 2;
    if (product(0x3p-149f32, 0.5f32) != 0x2p-149f32) return 3;
    if (quotient(1.0f64, 3.0f64) != 0x1.5555555555555p-2f64) return 4;
    if (widen(-0x1p-149f32) != -0x1p-149f64 || narrow(0x1.000001p0f64) != 1.0f32) return 5;
    if (less(-0.0f32, 0.0f32) || !less(-1.0f32, 0.0f32)) return 6;
    if (from_int(18446744073709551615u64) != 0x1p64f64 || to_int(-127.75f64) != -127i64) return 7;
    if (from_int(0u64) != 0.0f64) return 8;
    return 0;
}
