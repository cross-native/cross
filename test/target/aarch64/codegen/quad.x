// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("aapcs64")]] {
    [[noinline]] global f128 sum(in f128 a, in f128 b) { return a + b; }
    [[noinline]] global f128 difference(in f128 a, in f128 b) { return a - b; }
    [[noinline]] global f128 product(in f128 a, in f128 b) { return a * b; }
    [[noinline]] global f128 quotient(in f128 a, in f128 b) { return a / b; }
    [[noinline]] global f128 widen(in f64 x) { return x; }
    [[noinline]] global f32 narrow(in f128 x) { return x; }
    [[noinline]] global f128 from_int(in i128 x) { return x; }
    [[noinline]] global u128 to_int(in f128 x) { return x; }
    [[noinline]] global bool less(in f128 x, in f128 y) { return x < y; }
}

global i32 test_main() {
    if (sum(1.0f128, 0x1p-113f128) != 1.0f128) return 1;
    if (sum(1.0f128, 0x1.8p-112f128) != 0x1.0000000000000000000000000002p0f128) return 2;
    if (difference(0x1p-16382f128, 0x0.ffffffffffffffffffffffffffffp-16382f128)
        != 0x1p-16494f128) return 3;
    if (product(0x3p-16494f128, 0.5f128) != 0x2p-16494f128) return 4;
    if (quotient(1.0f128, 3.0f128) != 0x1.5555555555555555555555555555p-2f128) return 5;
    if (widen(-0x1p-1074f64) != -0x1p-1074f128) return 6;
    if (narrow(0x1.000001p0f128) != 1.0f32) return 7;
    if (from_int(-1267650600228229401496703205377i128)
        != -0x1.0000000000000000000000001p100f128) return 8;
    if (to_int(0x1.0000000000000000000000001p100f128)
        != 1267650600228229401496703205377u128) return 9;
    f128 nan = quotient(0.0f128, 0.0f128);
    if (less(nan, 1.0f128) || nan == nan || less(-0.0f128, 0.0f128)) return 10;
    if (!less(-2.0f128, -1.0f128)) return 11;
    return 0;
}
