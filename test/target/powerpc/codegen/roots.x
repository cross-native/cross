// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 single_root(f32 x) { return $::sqrt(x); }
[[noinline]] global f64 double_root(f64 x) { return $::sqrt(x); }
[[noinline]] global f32 inverse(f32 x) { return 1.0f32 / $::sqrt(x); }
[[noinline]] global f64 ratio(f64 x, f64 y) { return x / $::sqrt(y); }

union Single { f32 x; u32 bits; };
union Double { f64 x; u64 bits; };

static bool single(u32 in_bits, u32 expected) {
    union Single a;
    a.bits = in_bits;
    a.x = single_root(a.x);
    return a.bits == expected;
}

static bool wide(u64 in_bits, u64 expected) {
    union Double a;
    a.bits = in_bits;
    a.x = double_root(a.x);
    return a.bits == expected;
}

global i32 test() {
    if (!single(0, 0) || !single(0x80000000u32, 0x80000000u32)) return 1;
    if (!wide(0, 0) || !wide(0x8000000000000000u64, 0x8000000000000000u64)) return 2;
    if (!single(0x7f800000, 0x7f800000) || !wide(0x7ff0000000000000u64, 0x7ff0000000000000u64)) return 3;
    if (!single(1, 0x1a3504f3) || !single(0x007fffff, 0x1fffffff) || !single(0x7f7fffff, 0x5f7fffff)) return 4;
    if (!wide(1, 0x1e60000000000000u64) ||
        !wide(0x000fffffffffffffu64, 0x1fffffffffffffffu64) ||
        !wide(0x7fefffffffffffffu64, 0x5fefffffffffffffu64)) return 5;
    // Squared midpoints immediately above one and below four.
    if (!single(0x3f800001, 0x3f800000) || !single(0x407fffff, 0x3fffffff)) return 6;
    if (!wide(0x3ff0000000000001u64, 0x3ff0000000000000u64) ||
        !wide(0x400fffffffffffffu64, 0x3fffffffffffffffu64)) return 7;
    f32 n = single_root(-1.0f32);
    f64 m = double_root(-1.0f64);
    if (n == n || m == m || single_root(n) == n || double_root(m) == m) return 8;
    if (inverse(4.0f32) != 0.5f32 || ratio(6.0f64, 4.0f64) != 3.0f64) return 9;
    return 0;
}
