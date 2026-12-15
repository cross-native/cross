// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 visits;
static volatile f64 saved;

[[noinline]] global bool record(f64 x) {
    ++visits;
    return (saved = x) || 1;
}

[[noinline]] global bool discard(f32 x) {
    return (saved = x) && 0;
}

[[noinline]] global i32 common(f64 x, f64 y) {
    return x < y ? 37 : 37;
}

[[noinline]] global i32 checked(f64 x, i32 *result) {
    if (x >= -2147483648.0 && x < 2147483648.0) {
        i32 n = (i32)x;
        if ((f64)n == x && ((*result = n) || 1)) return 1;
    }
    return 0;
}

[[noinline]] global f64 pair(u32 kind, f64 x, i32 y, f64 z) {
    f64 a = 1.0;
    f64 b = 2.0;
    if ((kind == 1 ? ((a = x) || 1) : kind == 2 ? ((a = (f64)y) || 1) : 0) &&
        ((b = z) || 1)) return a * b;
    return -1.0;
}

global u32 test_entry() {
    f64 inf = 1.0 / 0.0;
    f64 nan = 0.0 / 0.0;
    if (!record(-0.0) || 1.0 / saved != -inf || visits != 1) return 1;
    if (!record(nan) || saved == saved || visits != 2) return 2;
    if (discard(0.0f32) || 1.0 / saved != inf) return 3;
    if (discard(-2.5f32) || saved != -2.5) return 4;
    if (common(nan, 0.0) != 37 || common(-inf, inf) != 37) return 5;
    if (1.0 / pair(1, -0.0, 1, 2.0) != -inf) return 6;
    f64 product = pair(1, nan, 0, 1.0);
    if (product == product || pair(2, nan, -3, inf) != -inf) return 7;
    if (pair(0, 1.0, 2, nan) != -1.0 || pair(2, 0.0, 2147483647, 0.5) != 1073741823.5) return 8;
    i32 n = 7;
    if (checked(nan, &n) || checked(inf, &n) || checked(-inf, &n) ||
        checked(2147483648.0, &n) || checked(-2147483649.0, &n) ||
        checked(0.5, &n) || n != 7) return 9;
    if (!checked(-2147483648.0, &n) || n != -2147483647 - 1) return 10;
    if (!checked(2147483647.0, &n) || n != 2147483647) return 11;
    if (!checked(-0.0, &n) || n != 0) return 12;
    return 0;
}

global u32 test_main() { return test_entry(); }
