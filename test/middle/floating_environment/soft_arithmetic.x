// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union single_bits { u32 bits; f32 value; };
union double_bits { u64 bits; f64 value; };

[[noinline]] static u32 add_bits(f32 x, f32 y) {
    union single_bits r;
    r.value = x + y;
    return r.bits;
}
[[noinline]] static u32 mul_bits(f32 x, f32 y) {
    union single_bits r;
    r.value = x * y;
    return r.bits;
}
[[noinline]] static u64 div_bits(f64 x, f64 y) {
    union double_bits r;
    r.value = x / y;
    return r.bits;
}
[[noinline]] static u32 ratio(f32 x, f32 y) {
    union single_bits r;
    r.value = x / y;
    return r.bits;
}
[[noinline]] static f32 square(f32 x) { return x * x; }
[[noinline]] static f32 norm(f32 x, f32 y) { return $::fabs(x) + $::fabs(y); }
[[noinline]] static f32 dot(f32 x, f32 y, f32 z) { return x * y + z; }
[[noinline]] static f64 scaled(i32 x, i32 y) { return (f64)x * (f64)y; }
[[noinline]] static f32 narrow(f64 x) { return (f32)x; }
[[noinline]] static f64 widen(f32 x) { return (f64)x; }
[[noinline]] static f32 from_int(i32 x) { return (f32)x; }
[[noinline]] static bool below(f32 x, f32 y) { return x < y; }

global i32 test_main() {
    if ($::runtime(add_bits(-0.0f32, -0.0f32)) != 0x80000000u32) return 1;
    if ($::runtime(add_bits(-1.0f32, 1.0f32)) != 0u32) return 2;
    if ($::runtime(add_bits(1.0f32, -0x1p-25f32)) != 0x3f800000u32) return 3;
    if ($::runtime(add_bits(1.0f32, -0x1.000002p-25f32)) != 0x3f7fffffu32) return 4;
    if ($::runtime(add_bits(0x1p-126f32, -0x1.fffffcp-127f32)) != 1u32) return 5;
    if ($::runtime(mul_bits(0x1.fffffep127f32, 2.0f32)) != 0x7f800000u32) return 6;
    if ($::runtime(mul_bits(0x3p-149f32, 0.5f32)) != 2u32) return 7;
    if ($::runtime(mul_bits(-0x1p-149f32, 0.5f32)) != 0x80000000u32) return 8;
    if ($::runtime(div_bits(0x5p-1074f64, 2.0f64)) != 2u64) return 9;
    if ($::runtime(div_bits(1.0f64, 3.0f64)) != 0x3fd5555555555555u64) return 10;
    if ($::runtime(div_bits(-1.0f64, 0.0f64)) != 0xfff0000000000000u64) return 11;
    if ($::runtime(widen(0x1p-149f32)) != 0x1p-149f64) return 12;
    if ($::runtime(narrow(0x1.ffffffp-127f64)) != 0x1p-126f32) return 13;
    if ($::runtime(from_int(16777219)) != 16777220.0f32) return 14;
    if ($::runtime(below(-0.0f32, 0.0f32))) return 15;
    if (!$::runtime(below(-2.0f32, -1.0f32))) return 16;
    // The final quotient digit needs a correction, with word and
    // halfword reciprocal estimates respectively.
    if ($::runtime(ratio(0x1.a27528p0f32, 0x1.bd61aep0f32)) != 0x3f708643u32) return 17;
    if ($::runtime(ratio(0x1.e7b654p0f32, 0x1.f1637ep0f32)) != 0x3f7b0509u32) return 18;
    if ($::runtime(div_bits(0x1.036c81e393326p0f64, 0x1.cad4fd945f756p0f64)) != 0x3fe217c2df13e4f0u64) return 19;
    if ($::runtime(div_bits(0x1.a03e1b0ba4c52p0f64, 0x1.40036bf961436p0f64)) != 0x3ff4cfaec87b2fedu64) return 20;
    if ($::runtime(norm(-0x1p-149f32, 0x1p-149f32)) != 0x1p-148f32) return 21;
    if ($::runtime(square(-0x1p-74f32)) != 0x1p-148f32) return 22;
    if ($::runtime(scaled(-17, 131)) != -2227.0f64) return 23;
    // The product rounds to one before the subtraction.
    if ($::runtime(dot(0x1.000002p0f32, 0x1.fffffcp-1f32, -1.0f32)) != 0.0f32) return 24;
    return 0;
}
