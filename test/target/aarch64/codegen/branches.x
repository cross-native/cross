// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Branches on one register and loop layout: zero tests of 32- and 64-bit
// values, unsigned tests against 0 and 1, sign tests at each width, one-bit
// masks, bools, bits of a comparison's zero extension, and loops whose test
// the layout moves to the bottom; and
// branches and selects on chains of comparisons. A call in each arm keeps
// the branches from becoming selects. test_main returns 0, or the number of
// the failed check.

volatile u64 zero = 0u64;

[[noinline]] static u32 mark(in u32 bits, in u32 bit) { return bits | bit; }

[[noinline]] static u32 zero32(in u32 a) {
    u32 bits = 0u32;
    if (a == 0u32) bits = mark(bits, 1u32);
    if (a != 0u32) bits = mark(bits, 2u32);
    return bits;
}

[[noinline]] static u32 zero64(in u64 a) {
    u32 bits = 0u32;
    if (a == 0u64) bits = mark(bits, 1u32);
    if (a != 0u64) bits = mark(bits, 2u32);
    return bits;
}

// Unsigned x > 0 and x >= 1 test x != 0, x <= 0 and x < 1 test x == 0.
[[noinline]] static u32 unsigned_zero(in u32 a, in u64 b) {
    u32 bits = 0u32;
    if (a > 0u32) bits = mark(bits, 1u32);
    if (a < 1u32) bits = mark(bits, 2u32);
    if (b >= 1u64) bits = mark(bits, 4u32);
    if (b <= 0u64) bits = mark(bits, 8u32);
    return bits;
}

[[noinline]] static u64 test_low_word(in u64 value, in u32 *p) {
    if ((i32)value == -1) *p += 1u32;
    return value;
}

[[noinline]] static u32 power_limit(in u32 x, in u64 y, in u32 n, in u32 m) {
    u32 bits = 0;
    if (x >= (1u32 << n)) bits = mark(bits, 1u32);
    if ((1u64 << m) > y) bits = mark(bits, 2u32);
    return bits;
}

[[noinline]] static u32 sign32(in i32 a) {
    u32 bits = 0u32;
    if (a < 0i32) bits = mark(bits, 1u32);
    if (a >= 0i32) bits = mark(bits, 2u32);
    if (a > -1i32) bits = mark(bits, 4u32);
    if (a <= -1i32) bits = mark(bits, 8u32);
    return bits;
}

[[noinline]] static u32 sign64(in i64 a) {
    u32 bits = 0u32;
    if (a < 0i64) bits = mark(bits, 1u32);
    if (a >= 0i64) bits = mark(bits, 2u32);
    return bits;
}

// A narrow value's sign is its top bit, whatever the register holds above.
[[noinline]] static u32 sign8(in i8 a, in i16 b) {
    u32 bits = 0u32;
    if (a < 0i8) bits = mark(bits, 1u32);
    if (b >= 0i16) bits = mark(bits, 2u32);
    return bits;
}

[[noinline]] static u32 bit32(in u32 a) {
    u32 bits = 0u32;
    if ((a & 0x40u32) != 0u32) bits = mark(bits, 1u32);
    if ((a & 0x80000000u32) == 0u32) bits = mark(bits, 2u32);
    return bits;
}

[[noinline]] static u32 bit64(in u64 a) {
    u32 bits = 0u32;
    if ((a & 0x10000000000u64) != 0u64) bits = mark(bits, 1u32);
    if ((a & 1u64) == 0u64) bits = mark(bits, 2u32);
    return bits;
}

[[noinline]] static u32 bit8(in u8 a) {
    u32 bits = 0u32;
    if ((a & 0x10u8) != 0u8) bits = mark(bits, 1u32);
    return bits;
}

[[noinline]] static u32 truth(in bool p) {
    u32 bits = 0u32;
    if (p) bits = mark(bits, 1u32);
    return bits;
}

// The zero extension of a 32-bit value is zero where the value is.
[[noinline]] static u32 extended(in u32 a) {
    u32 bits = 0u32;
    if ((u64)a == 0u64) bits = mark(bits, 1u32);
    return bits;
}

// A branch on bit 0 reads the comparison's flags. Any higher bit is
// clear. If the branch survives it must read the result of cset.
[[noinline]] static u32 compared_bits(in u32 a) {
    u32 bits = 0u32;
    if ((((a & 0xf0u32) != 0u32 ? 1u32 : 0u32) & 1u32) != 0u32) bits = mark(bits, 1u32);
    if ((((a & 0x0fu32) != 0u32 ? 1u32 : 0u32) & 4u32) != 0u32) bits = mark(bits, 2u32);
    return bits;
}

// Chains of comparisons: an or, an and, three comparisons, a constant
// beyond the conditional compare's immediate, and selects on floating and
// integer chains.
[[noinline]] static u32 either(in i32 a, in i32 b) {
    u32 bits = 0u32;
    if (a > 10i32 || b < -3i32) bits = mark(bits, 1u32);
    return bits;
}

[[noinline]] static u32 both(in u32 a, in u32 b) {
    u32 bits = 0u32;
    if (a == 7u32 && b != 100u32) bits = mark(bits, 1u32);
    return bits;
}

[[noinline]] static u32 three(in u64 a, in u64 b, in u64 c) {
    u32 bits = 0u32;
    if (a < b || b < c || c == 0u64) bits = mark(bits, 1u32);
    return bits;
}

[[noinline]] static f64 outside(in f64 x, in f64 low, in f64 high) {
    return (x < low || x > high) ? 0.0 : x;
}

[[noinline]] static u32 inside(in u32 x, in u32 low, in u32 high) {
    return (x >= low && x <= high) ? x : 0u32;
}

// Loops that test at the top: the layout puts each test after its body,
// and the entry takes a copy of it.
[[noinline]] static void copy_words(in u32 *target, in const u32 *source, in u32 count) {
    u32 left = count;
    u32 *to = target;
    const u32 *from = source;
    while (left != 0u32) {
        *to = *from;
        ++to;
        ++from;
        --left;
    }
}

[[noinline]] static u32 sum_below(in const u32 *items, in u32 count, in u32 limit) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < count; ++i) {
        if (items[i] < limit) sum = sum + items[i];
    }
    return sum;
}

[[noinline]] static u32 bits_set(in u64 x) {
    u32 count = 0u32;
    u64 rest = x;
    while (rest != 0u64) {
        rest = rest & (rest - 1u64);
        ++count;
    }
    return count;
}

[[noinline]] static u32 earlier(in const u32 *items, in u32 count) {
    u32 total = 0;
    for (u32 j = 1; j < count; ++j) {
        u32 i = j;
        while (i && items[i - 1] > items[j]) --i;
        total += i;
    }
    return total;
}

global u32 test_main() {
    const u64 z = zero;
    const u32 z32 = (u32)z;
    if (zero32(z32) != 1u32 || zero32(5u32 + z32) != 2u32) return 1u32;
    if (zero64(z) != 1u32 || zero64(0x100000000u64 + z) != 2u32) return 2u32;
    if (unsigned_zero(z32, z) != 10u32 || unsigned_zero(1u32 + z32, 0x8000000000000000u64 + z) != 5u32) {
        return 3u32;
    }
    if (sign32(-7i32 + (i32)z32) != 9u32 || sign32((i32)z32) != 6u32 ||
        sign32(0x7fffffffi32 + (i32)z32) != 6u32) {
        return 4u32;
    }
    if (sign64(-1i64 + (i64)z) != 1u32 || sign64(0x7fffffffffffffffi64 + (i64)z) != 2u32) return 5u32;
    if (sign8((i8)(0x80u32 + z32), 300i16 + (i16)z32) != 3u32 ||
        sign8(127i8 + (i8)z32, -1i16 + (i16)z32) != 0u32) {
        return 6u32;
    }
    if (bit32(0x40u32 + z32) != 3u32 || bit32(0x80000000u32 + z32) != 0u32) return 7u32;
    if (bit64(0x10000000001u64 + z) != 1u32 || bit64(2u64 + z) != 2u32) return 8u32;
    if (bit8(0x31u8 + (u8)z32) != 1u32 || bit8(0xefu8 + (u8)z32) != 0u32) return 9u32;
    if (truth(z == 0u64) != 1u32 || truth(z != 0u64) != 0u32) return 10u32;
    if (extended(z32) != 1u32 || extended(0x80000000u32 + z32) != 0u32) return 11u32;
    if (compared_bits(0xffu32 + z32) != 1u32 || compared_bits(z32) != 0u32) return 21u32;
    u32 source[5] = {1u32, 2u32, 3u32, 4u32, 5u32};
    u32 target[5] = {0u32, 0u32, 0u32, 0u32, 0u32};
    copy_words(&target[0], &source[0], 4u32 + z32);
    if (target[0] != 1u32 || target[3] != 4u32 || target[4] != 0u32) return 12u32;
    copy_words(&target[0], &source[1], z32);
    if (target[0] != 1u32) return 13u32;
    if (sum_below(&source[0], 5u32 + z32, 4u32) != 6u32 || sum_below(&source[0], z32, 4u32) != 0u32) {
        return 14u32;
    }
    if (bits_set(0xf0f0u64 + z) != 8u32 || bits_set(z) != 0u32) return 15u32;
    if (either(11i32 + (i32)z32, 0i32) != 1u32 || either(10i32, -4i32 + (i32)z32) != 1u32 ||
        either(10i32 + (i32)z32, -3i32) != 0u32) {
        return 16u32;
    }
    if (both(7u32 + z32, 99u32) != 1u32 || both(7u32 + z32, 100u32) != 0u32 ||
        both(8u32 + z32, 99u32) != 0u32) {
        return 17u32;
    }
    if (three(1u64 + z, 2u64, 3u64) != 1u32 || three(3u64 + z, 1u64, 2u64) != 1u32 ||
        three(3u64 + z, 2u64, 0u64) != 1u32 || three(3u64 + z, 3u64, 2u64) != 0u32) {
        return 18u32;
    }
    const f64 nan = (f64)z / (f64)z;
    if (outside(0.5 + (f64)z, 1.0, 2.0) != 0.0 || outside(2.5 + (f64)z, 1.0, 2.0) != 0.0 ||
        outside(1.5 + (f64)z, 1.0, 2.0) != 1.5 || outside(nan, 1.0, 2.0) == outside(nan, 1.0, 2.0)) {
        return 19u32;
    }
    if (inside(5u32 + z32, 5u32 + z32, 9u32 + z32) != 5u32 ||
        inside(9u32 + z32, 5u32 + z32, 9u32 + z32) != 9u32 ||
        inside(10u32 + z32, 5u32 + z32, 9u32 + z32) != 0u32 ||
        inside(4u32 + z32, 5u32 + z32, 9u32 + z32) != 0u32) {
        return 20u32;
    }
    u32 hits = 0;
    if (test_low_word(0x12345678ffffffffu64 + z, &hits) != 0x12345678ffffffffu64 ||
        test_low_word(0xffffffff00000000u64 + z, &hits) != 0xffffffff00000000u64 ||
        hits != 1u32) return 24u32;
    if (power_limit(z32, z, 0, 0) != 2u32 ||
        power_limit(z32 + 1u32, z + 1u64, 0, 0) != 1u32 ||
        power_limit(0x80000000u32, 0x7fffffffffffffffu64, z32 + 31, z32 + 63) != 3u32 ||
        power_limit(63u32, 0x8000000000000000u64, z32 + 6, z32 + 63) != 0u32) return 23u32;
    u32 mixed[5] = {4u32, 2u32, 7u32, 1u32, 3u32};
    u32 descending[5] = {5u32, 4u32, 3u32, 2u32, 1u32};
    if (earlier(&source[0], z32) != 0u32 || earlier(&source[0], z32 + 1u32) != 0u32 ||
        earlier(&source[0], z32 + 5u32) != 10u32 || earlier(&mixed[0], z32 + 5u32) != 6u32 ||
        earlier(&descending[0], z32 + 5u32) != 0u32) return 22u32;
    return 0u32;
}
