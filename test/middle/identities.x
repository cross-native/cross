// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each expression is a constant, an operand, or one operation.
[[noinline, runtime_only]] global i32 and_zero(i32 x, i32 y) { return x & y & 0; }
[[noinline, runtime_only]] global i32 and_self(i32 x, i32 y) { return x & x; }
[[noinline, runtime_only]] global i32 and_complement(i32 x, i32 y) { return x & ~x; }
[[noinline, runtime_only]] global i32 or_ones(i32 x, i32 y) { return x | -1; }
[[noinline, runtime_only]] global i32 or_self(i32 x, i32 y) { return x | x; }
[[noinline, runtime_only]] global i32 or_complement(i32 x, i32 y) { return x | ~x; }
[[noinline, runtime_only]] global i32 xor_self(i32 x, i32 y) { return x ^ x; }
[[noinline, runtime_only]] global i32 xor_complement(i32 x, i32 y) { return x ^ ~x; }
[[noinline, runtime_only]] global i32 xor_twice(i32 x, i32 y) { return x ^ y ^ x; }
[[noinline, runtime_only]] global i32 subtract_self(i32 x, i32 y) { return x - x; }
[[noinline, runtime_only]] global i32 subtract_sum(i32 x, i32 y) { return x + y - x; }
[[noinline, runtime_only]] global i32 subtract_difference(i32 x, i32 y) { return x - (x - y); }
[[noinline, runtime_only]] global i32 add_back(i32 x, i32 y) { return x - y + y; }
[[noinline, runtime_only]] global i32 add_negated(i32 x, i32 y) { return x + -x; }
[[noinline, runtime_only]] global i32 add_complement(i32 x, i32 y) { return x + ~x; }
[[noinline, runtime_only]] global i32 negate_twice(i32 x, i32 y) { return -(-x); }
[[noinline, runtime_only]] global i32 complement_twice(i32 x, i32 y) { return ~~x; }
[[noinline, runtime_only]] global i32 negate_difference(i32 x, i32 y) { return -(x - y); }
[[noinline, runtime_only]] global i32 add_minus(i32 x, i32 y) { return x + -y; }
[[noinline, runtime_only]] global i32 subtract_minus(i32 x, i32 y) { return x - -y; }
[[noinline, runtime_only]] global i32 and_or(i32 x, i32 y) { return x & (x | y); }
[[noinline, runtime_only]] global i32 or_and(i32 x, i32 y) { return x | (x & y); }
[[noinline, runtime_only]] global i32 separate_masks(i32 x, i32 y) { return (x & 12) & 3; }
[[noinline, runtime_only]] global i32 shifted_out(i32 x, i32 y) { return (i32)((u32)x << 4 & 15u32); }
[[noinline, runtime_only]] global i32 no_high_bits(i32 x, i32 y) { return (i32)((u32)x >> 28 & 0xf0u32); }
[[noinline, runtime_only]] global i32 shift_zero(i32 x, i32 y) { return 0 << (y & 31); }
[[noinline, runtime_only]] global i32 shift_ones(i32 x, i32 y) { return -1 >> (y & 31); }
[[noinline, runtime_only]] global i32 below_zero(i32 x, i32 y) { return (i32)((u32)x < 0u32); }
[[noinline, runtime_only]] global i32 at_least_zero(i32 x, i32 y) { return (i32)((u32)x >= 0u32); }
[[noinline, runtime_only]] global i32 at_most_all(i32 x, i32 y) { return (i32)((u32)x <= 0xffffffffu32); }
[[noinline, runtime_only]] global i32 above_most(i32 x, i32 y) { return (i32)(x > 2147483647); }
[[noinline, runtime_only]] global i32 below_least(i32 x, i32 y) { return (i32)(x < -2147483647 - 1); }

// The masks and flags become constants only once the callee is part of its caller.
static i32 select_mode(i32 value, i32 flags, u32 strict) {
    i32 result = value & flags;
    if ((strict & (u32)(value < flags)) | (u32)(flags == 3)) result += 5;
    return result - (value & flags);
}
[[noinline, runtime_only]] global i32 inlined(i32 x, i32 y) { return select_mode(x, 0, 0) + y; }
[[noinline, runtime_only]] global u64 wide(u64 x, u64 y) { return (x ^ y ^ x) - y + (x & ~x); }
[[noinline, runtime_only]] global u8 narrow(u8 x, u8 y) { return (u8)(x + y - x); }
// The constant becomes the bits of a floating-point value.
[[runtime_only, noinline]] global f32 floating_bits(u32 x) {
    union { u32 bits; f32 value; } both;
    both.bits = (x & ~x) + 0x40a00000u32;
    return both.value;
}

global i32 test_main() {
    // No sum of two of them overflows.
    const i32 values[] = { 0, 1, -1, 2, 7, 12, -8, 255, 65536, 0x12345678, -0x12345678, 0x3fffffff };
    for (u32 i = 0; i < sizeof(values) / sizeof(values[0]); i++)
        for (u32 j = 0; j < sizeof(values) / sizeof(values[0]); j++) {
            const i32 x = values[i], y = values[j];
            if (and_zero(x, y) != (0)) return 1;
            if (and_self(x, y) != (x)) return 2;
            if (and_complement(x, y) != (0)) return 3;
            if (or_ones(x, y) != (-1)) return 4;
            if (or_self(x, y) != (x)) return 5;
            if (or_complement(x, y) != (-1)) return 6;
            if (xor_self(x, y) != (0)) return 7;
            if (xor_complement(x, y) != (-1)) return 8;
            if (xor_twice(x, y) != (y)) return 9;
            if (subtract_self(x, y) != (0)) return 10;
            if (subtract_sum(x, y) != (y)) return 11;
            if (subtract_difference(x, y) != (y)) return 12;
            if (add_back(x, y) != (x)) return 13;
            if (add_negated(x, y) != (0)) return 14;
            if (add_complement(x, y) != (-1)) return 15;
            if (negate_twice(x, y) != (x)) return 16;
            if (complement_twice(x, y) != (x)) return 17;
            if (negate_difference(x, y) != (y - x)) return 18;
            if (add_minus(x, y) != (x - y)) return 19;
            if (subtract_minus(x, y) != (x + y)) return 20;
            if (and_or(x, y) != (x)) return 21;
            if (or_and(x, y) != (x)) return 22;
            if (separate_masks(x, y) != (0)) return 23;
            if (shifted_out(x, y) != (0)) return 24;
            if (no_high_bits(x, y) != (0)) return 25;
            if (shift_zero(x, y) != (0)) return 26;
            if (shift_ones(x, y) != (-1)) return 27;
            if (below_zero(x, y) != (0)) return 28;
            if (at_least_zero(x, y) != (1)) return 29;
            if (at_most_all(x, y) != (1)) return 30;
            if (above_most(x, y) != (0)) return 31;
            if (below_least(x, y) != (0)) return 32;
            if (inlined(x, y) != y) return 33;
            if (wide((u64)x, (u64)y) != 0u64) return 34;
            if (narrow((u8)x, (u8)y) != (u8)y) return 35;
            if (floating_bits((u32)x) != 5.0f32) return 36;
        }
    return 0;
}

global i32 test_entry() { return test_main(); }
