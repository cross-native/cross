// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of one integer against constants joined by && or || become one
// comparison where the values that pass form one range. test_entry returns
// zero when every combined test agrees with its tests evaluated separately
// and combined behind a call; it runs with -fno-eval-calls, so that the
// calls run.

[[noinline]] global bool either(in bool a, in bool b) { return a || b; }
[[noinline]] global bool both(in bool a, in bool b) { return a && b; }

[[noinline]] global i32 digits(in u8 c) {
    return (i32)(c >= 48u8) & (i32)(c <= 57u8);
}
[[noinline]] global i32 exponent(in u8 c) {
    return (i32)(c == 69u8) | (i32)(c == 101u8);
}
[[noinline]] global i32 masked(in u8 c) {
    return (-(i32)(c >= 48u8) & 12) & (-(i32)(c <= 57u8) & 4);
}
[[noinline]] global i32 selected(in u8 c) {
    return (c >= 48u8 ? 23 : 3) & (c <= 57u8 ? 15 : 3);
}
[[noinline]] global bool retested(in u8 c) {
    const i32 code = (c >= 48u8 ? 23 : 3) & (c <= 57u8 ? 15 : 3);
    return (u8)(code == 3);
}
[[noinline]] global i32 different(in u8 c) {
    return (c >= 48u8 ? 23 : 1) & (c <= 57u8 ? 15 : 3);
}

[[noinline]] global bool outside(in i32 x) {
    return x < -1048576 || x > 1048576;
}
[[noinline]] global bool inside(in i32 x) { return x >= -5 && x <= 7; }
[[noinline]] global bool mirrored(in i32 x) { return 10 < x && 20 > x; }
[[noinline]] global bool gap(in i32 x) { return x == 1 || x == 3; }
[[noinline]] global bool pair(in u8 x) { return x == 3u8 || x == 4u8; }
[[noinline]] global bool neither(in u32 x) { return x != 0u32 && x != 1u32; }
[[noinline]] global bool ends(in u32 x) {
    return x < 10u32 || x > 4294967280u32;
}
[[noinline]] global bool three(in u16 x) {
    return x == 1u16 || x == 2u16 || x == 3u16;
}
[[noinline]] global bool shifted(in u32 x) {
    return x - 10u32 < 5u32 || x == 15u32;
}
[[noinline]] global bool everything(in i16 x) { return x < 0i16 || x >= 0i16; }
[[noinline]] global bool nothing(in i64 x) { return x > 5i64 && x < 3i64; }
[[noinline]] global bool around_sign(in u64 x) {
    return x >= 9223372036854775800u64 && x <= 9223372036854775815u64;
}
[[noinline]] global bool extremes(in i64 x) {
    return x > 9223372036854775800i64 || x < -9223372036854775800i64;
}

[[noinline]] global u32 ordered(in u32 x) { return 9u32 + (31u32 & x); }
[[noinline]] global bool above(in u32 x) { return 30u32 < x; }

// All ones in the upper field of a run of bits and anything but zero below:
// the test for a NaN, its opposite, and shapes that are not one run.
[[noinline]] global bool nan64(in u64 x) {
    return (x & 0x7ff0000000000000u64) == 0x7ff0000000000000u64 && (x & 0xfffffffffffffu64) != 0u64;
}
[[noinline]] global bool number32(in i32 x) {
    return (x & 0x7f800000) != 0x7f800000 || (x & 0x7fffff) == 0;
}
[[noinline]] global i32 nan_branch(in u32 x) {
    if ((x & 0x7fffffu32) != 0u32 && (x & 0x7f800000u32) == 0x7f800000u32) return 5;
    return 6;
}
[[noinline]] global bool whole_field(in u32 x) {
    return (x & 0xfff00000u32) == 0xfff00000u32 && (x & 0xfffffu32) != 0u32;
}
[[noinline]] global bool split_field(in u32 x) {
    return (x & 0x7f000000u32) == 0x7f000000u32 && (x & 0x7fffffu32) != 0u32;
}
[[noinline]] global bool part_field(in u32 x) {
    return (x & 0x7f800000u32) == 0x7f000000u32 && (x & 0x7fffffu32) != 0u32;
}

// The first ladder can become a range. The second can use a jump table.
[[noinline]] global i32 short_ladder(in i32 x, in i32 y) {
    switch (x) {
    case 10: case 11: case 12: return y * 72;
    default: return y - 9;
    }
}

[[noinline]] global i32 long_ladder(in i32 x, in i32 y) {
    switch (x) {
    case 10: case 11: case 12: case 13: case 14: return y * 72;
    default: return y - 9;
    }
}

[[noinline]] global i32 kept(in i32 x, in i32 y) {
    switch (x) {
    case 10: case 11: return y * 72;
    case 12: return y + 41;
    case 13: return y * 7;
    case 14: return y * 5;
    case 15: return y + 31;
    case 16: return y * 3;
    case 17: return y - 82;
    default: return y - 9;
    }
}

static const i64 probes[] = {
    0i64, 1i64, 2i64, 3i64, 4i64, 5i64, 6i64, 7i64, 8i64, 9i64, 10i64,
    11i64, 14i64, 15i64, 16i64, 19i64, 20i64, 21i64, -1i64, -4i64, -5i64,
    -6i64, 1048575i64, 1048576i64, 1048577i64, -1048575i64, -1048576i64,
    -1048577i64, 32767i64, -32768i64, 65535i64, 2147483647i64,
    -2147483648i64, 4294967280i64, 4294967281i64, 4294967295i64,
    9223372036854775799i64, 9223372036854775800i64, 9223372036854775801i64,
    9223372036854775807i64, -9223372036854775807i64 - 1i64,
    -9223372036854775801i64, -9223372036854775800i64,
    -9223372036854775799i64,
};

global u32 test_entry() {
    u32 failures = 0u32;
    for (u32 k = 0; k < 256; ++k) {
        const u8 c = (u8)k;
        const bool digit = both(k >= 48, k <= 57);
        if (digits(c) != (i32)digit || masked(c) != (digit ? 4 : 0)) ++failures;
        if (selected(c) != (digit ? 7 : 3)) ++failures;
        if (retested(c) == digit) ++failures;
        if (different(c) != (digit ? 7 : k < 48 ? 1 : 3)) ++failures;
        if (exponent(c) != (i32)either(k == 69, k == 101)) ++failures;
    }
    for (uptr k = 0; k < sizeof(probes) / sizeof(probes[0]); ++k) {
        const i64 wide = probes[k];
        const i32 x = (i32)wide;
        if (outside(x) != either(x < -1048576, x > 1048576)) ++failures;
        if (inside(x) != both(x >= -5, x <= 7)) ++failures;
        if (mirrored(x) != both(10 < x, 20 > x)) ++failures;
        if (gap(x) != either(x == 1, x == 3)) ++failures;
        const u8 small = (u8)wide;
        if (pair(small) != either(small == 3u8, small == 4u8)) ++failures;
        const u32 word = (u32)wide;
        if (ordered(word) != (word & 31u32) + 9u32 || above(word) != (word > 30u32)) ++failures;
        if (neither(word) != both(word != 0u32, word != 1u32)) ++failures;
        if (ends(word) != either(word < 10u32, word > 4294967280u32)) {
            ++failures;
        }
        const u16 half = (u16)wide;
        if (three(half) !=
            either(either(half == 1u16, half == 2u16), half == 3u16)) {
            ++failures;
        }
        if (shifted(word) != either(word - 10u32 < 5u32, word == 15u32)) {
            ++failures;
        }
        if (!everything((i16)wide)) ++failures;
        if (nothing(wide)) ++failures;
        const u64 unsigned_wide = (u64)wide;
        if (around_sign(unsigned_wide) !=
            both(unsigned_wide >= 9223372036854775800u64,
                 unsigned_wide <= 9223372036854775815u64)) {
            ++failures;
        }
        if (extremes(wide) != either(wide > 9223372036854775800i64,
                                     wide < -9223372036854775800i64)) {
            ++failures;
        }
    }
    // Every combination of exponent and mantissa patterns, with both signs.
    const u32 tops[] = {0u32, 0x7f800000u32, 0x7f000000u32, 0x7f7fffffu32, 0x3f800000u32, 0xfff00000u32, 0xffe00000u32};
    const u32 lows[] = {0u32, 1u32, 0x400000u32, 0x7fffffu32, 0xfffffu32};
    for (u32 k = 0; k < 7 * 5 * 2; ++k) {
        const u32 word = (tops[k % 7] | lows[k / 7 % 5]) ^ (k / 35 << 31);
        const bool full = both((word & 0x7f800000u32) == 0x7f800000u32, (word & 0x7fffffu32) != 0u32);
        if (number32((i32)word) == full || nan_branch(word) != 6 - (full ? 1 : 0)) ++failures;
        if (whole_field(word) != both(word >> 20 == 0xfffu32, (word & 0xfffffu32) != 0u32)) ++failures;
        if (split_field(word) != both((word >> 24 & 0x7fu32) == 0x7fu32, (word & 0x7fffffu32) != 0u32)) ++failures;
        if (part_field(word) != both((word >> 23 & 0xffu32) == 0xfeu32, (word & 0x7fffffu32) != 0u32)) ++failures;
        for (u32 low = 0; low < 3; ++low) {
            // 0x7f800000 and 0xfff00000 give a full and a partly full exponent of a double.
            const u64 wide = ((u64)word << 32 | (u64)low * 0x80000000u64);
            if (nan64(wide) != both((wide >> 52 & 0x7ffu64) == 0x7ffu64, (wide << 12) != 0u64)) ++failures;
        }
    }
    const i32 expected[] = {-4, 360, 360, 46, 35, 25, 36, 15, -77, -4};
    for (i32 i = 9; i <= 18; ++i) {
        if (short_ladder(i, 5) != (10 <= i && i <= 12 ? 360 : -4)) ++failures;
        if (long_ladder(i, 5) != (10 <= i && i <= 14 ? 360 : -4)) ++failures;
        if (kept(i, 5) != expected[i - 9]) ++failures;
    }
    return failures;
}
