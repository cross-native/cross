// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Selects between a floating value and its negation by its sign, which
// MAXSS and MINSS compute, keep the bits of zeros and NaNs. test_main
// returns zero when they do.

[[noinline]] global f32 absolute(f32 a) { return a < 0.0f32 ? -a : a; }
[[noinline]] global f32 absolute_greater(f32 a) { return a > 0.0f32 ? a : -a; }
[[noinline]] global f32 negative(f32 a) { return a < 0.0f32 ? a : -a; }
[[noinline]] global f32 negative_greater(f32 a) { return a > 0.0f32 ? -a : a; }
[[noinline]] global f32 absolute_equal(f32 a) { return a <= 0.0f32 ? -a : a; }
[[noinline]] global f32 absolute_minus_zero(f32 a) { return -0.0f32 > a ? -a : a; }
[[noinline]] global f64 absolute_long(f64 a) { return a < 0.0 ? -a : a; }
[[noinline]] global f64 negative_long(f64 a) { return 0.0 < a ? -a : a; }
// Not the negation of the tested value.
[[noinline]] global f32 other(f32 a, f32 b) { return a < 0.0f32 ? -b : b; }
[[noinline]] global f32 shifted(f32 a) { return a < 1.0f32 ? -a : a; }

union Single { u32 bits; f32 value; };
union Double { u64 bits; f64 value; };

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }
static f32 single(u32 bits) {
    union Single s;
    s.bits = bits;
    return s.value;
}
static u32 of_single(f32 value) {
    union Single s;
    s.value = value;
    return s.bits;
}
static f64 double_of(u64 bits) {
    union Double s;
    s.bits = bits;
    return s.value;
}
static u64 of_double(f64 value) {
    union Double s;
    s.value = value;
    return s.bits;
}

static const u32 patterns[10] = {0x00000000u32, 0x80000000u32, 0x3f800000u32, 0xbf800000u32, 0x00000001u32,
                                 0x80000001u32, 0x7f800000u32, 0xff800000u32, 0x7fc01234u32, 0xffc01234u32};

global u32 test_main() {
    for (u32 i = 0; i < 10; ++i) {
        const u32 bits = patterns[i], flipped = bits ^ 0x80000000u32;
        const bool ordered = i > 1 && i < 8;
        const bool below = ordered && (bits >> 31) != 0, above = ordered && !below;
        const f32 a = single(bits);
        expect(of_single(absolute(a)) == (below ? flipped : bits));
        expect(of_single(absolute_greater(a)) == (above ? bits : flipped));
        expect(of_single(negative(a)) == (below ? bits : flipped));
        expect(of_single(negative_greater(a)) == (above ? flipped : bits));
        expect(of_single(absolute_equal(a)) == (below || i < 2 ? flipped : bits));
        expect(of_single(absolute_minus_zero(a)) == (below ? flipped : bits));
        expect(of_single(other(a, single(0x40490fdbu32))) == (below ? 0xc0490fdbu32 : 0x40490fdbu32));
        // The upper word of an f64, which is a NaN for none of them.
        const u64 wide = (u64)bits << 32, turned = wide ^ 0x8000000000000000u64;
        const f64 b = double_of(wide);
        const bool long_below = i > 1 && (bits >> 31) != 0;
        expect(of_double(absolute_long(b)) == (long_below ? turned : wide));
        expect(of_double(negative_long(b)) == (i > 1 && !long_below ? turned : wide));
    }
    const u64 nan = 0x7ff8000000001234u64;
    expect(of_double(absolute_long(double_of(nan))) == nan && of_double(negative_long(double_of(nan))) == nan);
    expect(shifted(0.5f32) == -0.5f32 && shifted(-2.0f32) == 2.0f32 && shifted(1.0f32) == 1.0f32);
    return failures;
}

global u32 test_entry() { return test_main(); }
