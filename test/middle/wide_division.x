// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Compare variable division with an independent bit-at-a-time reference.
// Calls stay at runtime, including for the boundary values in the tables.
global volatile u32 division_effect = 0u32;

volatile u64 divisors64[10] = {0x1u64, 0xffffffffu64, 0x100000000u64, 0x100000001u64, 0x8000000000000000u64, 0xffffffffffffffffu64, 0x3u64, 0x8001u64, 0x8000ffffu64, 0x7fffffff00000001u64};
[[noinline, runtime_only]] static u64 quotient64(in u64 n, in u64 d) { return n / d; }
[[noinline, runtime_only]] static u64 remainder64(in u64 n, in u64 d) { return n % d; }
[[noinline, runtime_only]] static i64 signed_quotient64(in i64 n, in i64 d) { return n / d; }
[[noinline, runtime_only]] static i64 signed_remainder64(in i64 n, in i64 d) { return n % d; }

[[noinline, runtime_only]] static u64 combined64(in u64 n, in u64 d) {
    u64 q = n / d;
    division_effect = division_effect + 1u32;
    u64 r = n % d;
    return q * 31u64 + r;
}

[[noinline, runtime_only]] static u64 signed_combined64(in i64 n, in i64 d) {
    i64 q = n / d;
    division_effect = division_effect + 1u32;
    i64 r = n % d;
    return (u64)q * 31u64 + (u64)r;
}

[[noinline, runtime_only]] static bool check64(in u64 n, in u64 d) {
    u64 q = 0u64;
    u64 r = 0u64;
    for (u32 bit = 64u32; bit != 0u32; bit = bit - 1u32) {
        r = (r << 1u32) | ((n >> (bit - 1u32)) & 1u64);
        if (r >= d) { r = r - d; q = q | (1u64 << (bit - 1u32)); }
    }
    if (quotient64(n, d) != q || remainder64(n, d) != r ||
        combined64(n, d) != q * 31u64 + r) return (bool)0u32;
    // Keep signed magnitudes representable; minimum/-1 is undefined.
    if (n <= (0x7fffffffffffffffu64) && d <= (0x7fffffffffffffffu64)) {
        for (u32 sign = 0u32; sign < 4u32; sign = sign + 1u32) {
            i64 a = (sign & 1u32) != 0u32 ? -(i64)n : (i64)n;
            i64 b = (sign & 2u32) != 0u32 ? -(i64)d : (i64)d;
            i64 expected_q = (sign == 1u32 || sign == 2u32) ? -(i64)q : (i64)q;
            i64 expected_r = (sign & 1u32) != 0u32 ? -(i64)r : (i64)r;
            if (signed_quotient64(a, b) != expected_q ||
                signed_remainder64(a, b) != expected_r ||
                signed_combined64(a, b) != (u64)expected_q * 31u64 + (u64)expected_r) return (bool)0u32;
        }
    }
    return (bool)1u32;
}

static u32 run64() {
    for (u32 index = 0u32; index < 10u32; index = index + 1u32) {
        u64 d = divisors64[index];
        if (!check64(0u64, d) || !check64(d - 1u64, d) ||
            !check64(d, d) || !check64(d + 1u64, d) ||
            !check64(~0u64, d) || !check64(~0u64 >> 1u32, d)) return 64u32;
    }
    // Exercise every normalization count and mixed quotient digits.
    for (u32 shift = 0u32; shift < 64u32; shift = shift + 1u32) {
        u64 d = (1u64 << shift) | 1u64;
        if (!check64(~0u64 - 0x1234567u64, d) ||
            !check64(0xfedcba9876543210u64, d)) return 65u32;
    }
    // Both digit corrections are needed for this numerator/divisor.
    if (!check64(0x60938398de56d400u64, 0x90e8ea7au64)) return 67u32;
    i64 minimum = (i64)(1u64 << 63u32);
    if (signed_quotient64(minimum, 1i64) != minimum ||
        signed_remainder64(minimum, 1i64) != 0i64 ||
        signed_quotient64(minimum, -2i64) != (i64)(1u64 << 62u32) ||
        signed_remainder64(minimum, -2i64) != 0i64) return 66u32;
    return 0u32;
}

volatile u128 divisors128[16] = {0x1u128, 0xffffffffu128, 0x100000000u128, 0x100000001u128, 0x8000000000000000u128, 0xffffffffffffffffu128, 0x10000000000000001u128, 0xffffffffffffffffffffffffu128, 0x1000000000000000000000000u128, 0x1000000000000000000000001u128, 0x80000000000000000000000000000000u128, 0xffffffffffffffffffffffffffffffffu128, 0x3u128, 0x8001u128, 0x8000ffffu128, 0x7fffffff00000001u128};
[[noinline, runtime_only]] static u128 quotient128(in u128 n, in u128 d) { return n / d; }
[[noinline, runtime_only]] static u128 remainder128(in u128 n, in u128 d) { return n % d; }
[[noinline, runtime_only]] static i128 signed_quotient128(in i128 n, in i128 d) { return n / d; }
[[noinline, runtime_only]] static i128 signed_remainder128(in i128 n, in i128 d) { return n % d; }

[[noinline, runtime_only]] static u128 combined128(in u128 n, in u128 d) {
    u128 q = n / d;
    division_effect = division_effect + 1u32;
    u128 r = n % d;
    return q * 31u128 + r;
}

[[noinline, runtime_only]] static u128 signed_combined128(in i128 n, in i128 d) {
    i128 q = n / d;
    division_effect = division_effect + 1u32;
    i128 r = n % d;
    return (u128)q * 31u128 + (u128)r;
}

[[noinline, runtime_only]] static bool check128(in u128 n, in u128 d) {
    u128 q = 0u128;
    u128 r = 0u128;
    for (u32 bit = 128u32; bit != 0u32; bit = bit - 1u32) {
        r = (r << 1u32) | ((n >> (bit - 1u32)) & 1u128);
        if (r >= d) { r = r - d; q = q | (1u128 << (bit - 1u32)); }
    }
    if (quotient128(n, d) != q || remainder128(n, d) != r ||
        combined128(n, d) != q * 31u128 + r) return (bool)0u32;
    // Keep signed magnitudes representable; minimum/-1 is undefined.
    if (n <= (0x7fffffffffffffffffffffffffffffffu128) && d <= (0x7fffffffffffffffffffffffffffffffu128)) {
        for (u32 sign = 0u32; sign < 4u32; sign = sign + 1u32) {
            i128 a = (sign & 1u32) != 0u32 ? -(i128)n : (i128)n;
            i128 b = (sign & 2u32) != 0u32 ? -(i128)d : (i128)d;
            i128 expected_q = (sign == 1u32 || sign == 2u32) ? -(i128)q : (i128)q;
            i128 expected_r = (sign & 1u32) != 0u32 ? -(i128)r : (i128)r;
            if (signed_quotient128(a, b) != expected_q ||
                signed_remainder128(a, b) != expected_r ||
                signed_combined128(a, b) != (u128)expected_q * 31u128 + (u128)expected_r) return (bool)0u32;
        }
    }
    return (bool)1u32;
}

static u32 run128() {
    for (u32 index = 0u32; index < 16u32; index = index + 1u32) {
        u128 d = divisors128[index];
        if (!check128(0u128, d) || !check128(d - 1u128, d) ||
            !check128(d, d) || !check128(d + 1u128, d) ||
            !check128(~0u128, d) || !check128(~0u128 >> 1u32, d)) return 128u32;
    }
    // Exercise every normalization count and mixed quotient digits.
    for (u32 shift = 0u32; shift < 128u32; shift = shift + 1u32) {
        u128 d = (1u128 << shift) | 1u128;
        if (!check128(~0u128 - 0x1234567u128, d) ||
            !check128(0xfedcba9876543210fedcba9876543210u128, d)) return 129u32;
    }
    // Both digit corrections are needed for this numerator/divisor.
    if (!check128(0x7669db14fe4b81401dcd231df2521488u128, 0x8cce5f98db639951u128)) return 131u32;
    i128 minimum = (i128)(1u128 << 127u32);
    if (signed_quotient128(minimum, 1i128) != minimum ||
        signed_remainder128(minimum, 1i128) != 0i128 ||
        signed_quotient128(minimum, -2i128) != (i128)(1u128 << 126u32) ||
        signed_remainder128(minimum, -2i128) != 0i128) return 130u32;
    return 0u32;
}

global u32 test_entry() { return run64() | run128(); }
global u32 test_main() { return test_entry(); }
