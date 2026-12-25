// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Functions both sides of whose tests return, and absolute values.
// test_main returns zero when they agree with their definitions.

[[noinline]] global i32 lesser(i32 a, i32 b) { if (a < b) return a; return b; }
[[noinline]] global i32 lesser_next(i32 a, i32 b) { if (a < b) return a + 1; return b; }
[[noinline]] global i32 ten_or_twenty(i32 a, i32 b) { if (a < b) return 10; return 20; }
[[noinline]] global i32 nine_or_eight(i32 a, i32 b) { if (a < b) return 9; return 8; }
[[noinline]] global i32 one_or(i32 a, i32 b, i32 c) { if (a < b) return 1; return c; }
[[noinline]] global i32 ones_or(i32 a, i32 b, i32 c) { if (a < b) return c; return -1; }
[[noinline]] global i64 one_or_long(i64 a, i64 b, i64 c) { if (a < b) return 1; return c; }
[[noinline]] global u8 ones_or_byte(i32 a, i32 b, u8 c) { if (a < b) return 255; return c; }
[[noinline]] global i32 order(i32 a, i32 b) { if (a < b) return -1; if (a > b) return 1; return 0; }
[[noinline]] global i32 order_unsigned(u32 a, u32 b) { if (a < b) return -1; if (a > b) return 1; return 0; }
[[noinline]] global i32 sign(i32 a) { return a > 0 ? 1 : a < 0 ? -1 : 0; }
[[noinline]] global i32 sign_early(i32 a) { if (a < 0) return -1; if (a > 0) return 1; return 0; }
[[noinline]] global i32 kinds(i32 a, i32 b) { if (a < b) return 1; if (a == b) return 2; return 3; }
[[noinline]] global i32 implied(i32 a) { if (a > 10) { if (a > 5) return 1; return 2; } return 3; }
[[noinline]] global i32 clamped(i32 a, i32 low, i32 high) { if (a < low) return low; if (a > high) return high; return a; }
[[noinline]] global i32 loaded(const i32 *p) { if (!p) return -1; return *p; }
[[noinline]] global f32 lesser_real(f32 a, f32 b) { if (a < b) return a; return b; }
[[noinline]] global f32 real_sign(f32 a) { if (a < 0.0f32) return -1.0f32; return 1.0f32; }

[[noinline]] global f32 absolute(f32 a) { return a < 0.0f32 ? -a : a; }
[[noinline]] global f32 absolute_greater(f32 a) { return a > 0.0f32 ? a : -a; }
[[noinline]] global f64 absolute_long(f64 a) { if (a < 0.0) a = -a; return a; }
[[noinline]] global f32 negative(f32 a) { return a < 0.0f32 ? a : -a; }
[[noinline]] global f32 negative_greater(f32 a) { return a > 0.0f32 ? -a : a; }
[[noinline]] global f32 absolute_equal(f32 a) { return a <= 0.0f32 ? -a : a; }
[[noinline]] global f32 sum_of_absolutes(const f32 *p, i32 n) {
    f32 sum = 0.0f32;
    for (i32 i = 0; i < n; ++i) {
        f32 x = p[i];
        if (x < 0.0f32) x = -x;
        sum += x;
    }
    return sum;
}

union Single { f32 value; u32 bits; };
union Double { f64 value; u64 bits; };
static u32 bits_of(f32 value) {
    union Single s;
    s.value = value;
    return s.bits;
}
static u64 long_bits_of(f64 value) {
    union Double s;
    s.value = value;
    return s.bits;
}

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

static const i32 numbers[9] = {-2147483647 - 1, -100, -1, 0, 1, 5, 7, 11, 2147483647};
static const f32 reals[8] = {-3.5f32, -1.0f32, -0.0f32, 0.0f32, 0.25f32, 1.0f32, 7.0f32, 1.0e30f32};

global u32 test_main() {
    for (u32 i = 0; i < 9; ++i) {
        const i32 a = numbers[i];
        // Index I orders the numbers.
        expect(sign(a) == (i > 3 ? 1 : 0) - (i < 3 ? 1 : 0) && sign_early(a) == sign(a));
        expect(implied(a) == (i > 6 ? 1 : 3) && loaded(&numbers[i]) == a);
        for (u32 k = 0; k < 9; ++k) {
            const i32 b = numbers[k];
            const bool less = i < k;
            expect(lesser(a, b) == numbers[less ? i : k]);
            if (a != 2147483647) expect(lesser_next(a, b) == numbers[less ? i : k] + (less ? 1 : 0));
            expect(ten_or_twenty(a, b) == 20 - 10 * (i32)less && nine_or_eight(a, b) == 8 + (i32)less);
            expect(one_or(a, b, 77) == 77 - 76 * (i32)less && ones_or(a, b, 77) == -1 + 78 * (i32)less);
            expect(one_or_long(a, b, 1000000000000) == (less ? 1i64 : 1000000000000i64));
            expect(ones_or_byte(a, b, (u8)k) == (less ? 255u8 : (u8)k));
            expect(order(a, b) == (i32)(i > k) - (i32)less && kinds(a, b) == 3 - 2 * (i32)less - (i32)(i == k));
            const u32 x = (u32)a, y = (u32)b;
            expect(order_unsigned(x, y) == (i32)(x > y) - (i32)(x < y));
            for (u32 m = k; m < 9; ++m)
                expect(clamped(a, b, numbers[m]) == numbers[i < k ? k : i > m ? m : i]);
        }
    }
    expect(loaded((const i32 *)0) == -1);
    f32 sum = 0.0f32;
    for (u32 i = 0; i < 8; ++i) {
        const f32 a = reals[i];
        const u32 plain = bits_of(a), flipped = plain ^ 0x80000000u32;
        const bool below = i < 2, above = i > 3;
        expect(bits_of(absolute(a)) == (below ? flipped : plain) && bits_of(absolute_greater(a)) == (above ? plain : flipped));
        expect(bits_of(negative(a)) == (below ? plain : flipped) && bits_of(negative_greater(a)) == (above ? flipped : plain));
        expect(bits_of(absolute_equal(a)) == (above ? plain : flipped));
        expect(long_bits_of(absolute_long(a)) == (long_bits_of(a) ^ (below ? 0x8000000000000000u64 : 0u64)));
        expect(real_sign(a) == (below ? -1.0f32 : 1.0f32));
        sum += below ? -a : a;
        for (u32 k = 0; k < 8; ++k)
            expect(bits_of(lesser_real(a, reals[k])) == bits_of(a < reals[k] ? a : reals[k]));
    }
    expect(sum_of_absolutes(reals, 8) == sum);
    return failures;
}

global u32 test_entry() { return test_main(); }
