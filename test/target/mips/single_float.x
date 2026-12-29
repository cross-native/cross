// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Doubles in software beside a single-precision FPU. Each function returns
// a different value for every step that fails.

struct Mixed {
    f32 single;
    f64 twice;
    i32 word;
};

[[noinline]] static f64 add(f64 a, f64 b) { return a + b; }
[[noinline]] static f64 scale(f32 x, f64 y, i32 n, f32 z) { return (f64)x * y / (f64)n - (f64)z; }
[[noinline]] static f32 narrow(f64 x) { return (f32)x; }
[[noinline]] static f64 widen(f32 x) { return (f64)x; }
[[noinline]] static f64 fraction(i64 n, u32 d) { return (f64)n / (f64)d; }
[[noinline]] static i64 whole(f64 x) { return (i64)x; }
[[noinline]] static u32 unsigned_word(f32 x) { return (u32)x; }
[[noinline]] static i32 word(f32 x) { return (i32)x; }
[[noinline]] static f32 from_long(i64 x) { return (f32)x; }
[[noinline]] static bool ordered(f64 a, f64 b) { return a < b; }
[[noinline]] static f64 root(f64 x) { return $::sqrt(x); }
[[noinline]] static struct Mixed step(struct Mixed m) {
    m.twice = m.twice * 0.5 + (f64)m.single;
    m.single *= 2.0f32;
    ++m.word;
    return m;
}

[[noinline, variadic(void *ap "va_list")]]
static f64 total(i32 n, ...) {
    f64 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += $::variadic_next(ap, f64);
    return sum;
}

[[noinline]] static f64 dot(const f32 *a, const f64 *b, i32 n) {
    f64 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += (f64)a[i] * b[i];
    return sum;
}

global volatile f64 cell = 1.5;

global u32 test_entry() {
    if (add(0.1, 0.2) != 0.30000000000000004) return 1;
    if (scale(1.5f32, 4.0, 3, 0.25f32) != 1.75) return 2;
    if (narrow(16777217.0) != 16777216.0f32) return 3;
    if (widen(0.1f32) != 0.10000000149011612) return 4;
    if (fraction(-9007199254740993, 2) != -4503599627370496.0) return 5;
    if (whole(-4294967297.75) != -4294967297) return 6;
    if (unsigned_word(4294967040.0f32) != 4294967040u32 || word(-4194305.5f32) != -4194305) return 7;
    if (from_long(16777219) != 16777220.0f32) return 8;
    if (!ordered(-0.5, 0.25) || ordered(0.25, -0.5)) return 9;
    if (root(2.0) != 1.4142135623730951) return 10;
    struct Mixed m = { 0.5f32, 3.0, 7 };
    m = step(step(m));
    if (m.single != 2.0f32 || m.twice != 2.0 || m.word != 9) return 11;
    if (total(3, 1.5, 2.25, -4.0) != -0.25) return 12;
    f32 a[3] = { 1.0f32, 2.0f32, 3.0f32 };
    f64 b[3] = { 0.5, 0.25, 0.125 };
    if (dot(a, b, 3) != 1.375) return 13;
    cell = cell * cell;
    if (cell != 2.25) return 14;
    return 0;
}
