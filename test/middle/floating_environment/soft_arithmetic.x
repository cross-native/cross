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
    return 0;
}
