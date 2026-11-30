// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define ROOT_TEST(FLOAT, UINT, NAME, VALUE, ROOT) \
    union NAME##_bits { FLOAT value; UINT bits; }; \
    [[noinline]] static FLOAT NAME##_runtime(in FLOAT x) { return $::sqrt(x); } \
    static UINT NAME##_bits_of(in FLOAT x) { union NAME##_bits b; b.value = x; return b.bits; } \
    static bool NAME##_check(in FLOAT x, in FLOAT folded) { \
        return NAME##_bits_of($::runtime(NAME##_runtime(x))) == NAME##_bits_of(folded); \
    } \
    $::static_assert($::sqrt(VALUE) == (ROOT), "exact square root")

ROOT_TEST(f128, u128, quad, 9.0f128, 3.0f128);
static f128 quad_from_bits(in u128 bits) { union quad_bits b; b.bits = bits; return b.value; }
#if defined(SOFT_SCALARS)
ROOT_TEST(f32, u32, single, 9.0f32, 3.0f32);
ROOT_TEST(f64, u64, double_precision, 9.0f64, 3.0f64);
#endif

#define CHECK(NAME, X) NAME##_check((X), $::eval($::sqrt(X)))
global u32 test_entry() {
    if (!CHECK(quad, 0.0f128) || !CHECK(quad, -0.0f128)) return 1;
    if (!CHECK(quad, 0x1p-16494f128) || !CHECK(quad, 0x3p-16494f128)) return 2;
    if (!CHECK(quad, 0x1.ffffffffffffffffffffffffffffp16383f128)) return 3;
    if (!CHECK(quad, 0x1.0000000000000000000000000001p0f128) ||
        !CHECK(quad, 0x1.0000000000000000000000000002p0f128)) return 4;
    if (!CHECK(quad, 9.0f128) || !CHECK(quad, 2.0f128) || !CHECK(quad, -1.0f128)) return 5;
    if (!CHECK(quad, 1.0f128 / 0.0f128) || !CHECK(quad, -1.0f128 / 0.0f128) ||
        !CHECK(quad, 0.0f128 / 0.0f128)) return 6;
    if (!CHECK(quad, quad_from_bits(0x7fff800000000123456789abcdef1234u128)) ||
        !CHECK(quad, quad_from_bits(0xffff000000000123456789abcdef1234u128))) return 9;
#if defined(SOFT_SCALARS)
    if (!CHECK(single, 0x1p-149f32) || !CHECK(single, -0.0f32) ||
        !CHECK(single, 0x1.000002p0f32) || !CHECK(single, -1.0f32)) return 7;
    if (!CHECK(double_precision, 0x1p-1074f64) || !CHECK(double_precision, -0.0f64) ||
        !CHECK(double_precision, 0x1.0000000000001p0f64) ||
        !CHECK(double_precision, -1.0f64)) return 8;
#endif
    return 0;
}
