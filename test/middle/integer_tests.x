// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each row gives an expression and a simpler way to compute it.
#define U(n) ((u32)(n))
#define W(n) ((u64)(u32)(n))
#define PICK(test) ((test) ? 3 : 5)
#define RULES(M) \
    M(word_equality, W(x) == W(-1), U(x) == U(-1)) \
    M(word_too_large, W(x) > W(-1), 0) \
    M(true_bits, ((x | 9) & 15) == 3, 0) \
    M(limit, (x & 63) < 64, 1) \
    M(nested_select, (PICK(x < y) & 1) == 1, 1) \
    M(same_constant, x + 7 == y + 7, x == y) \
    M(order_inverse, (x <= y) == 0, x > y) \
    M(reverse_reverse, 5 - (7 - x), x - 2) \
    M(fixed_shift, ((x & 7) | 16) >> 3, 2) \
    M(mask_conflict, (x & 13) == 2, 0) \
    M(required_bit, (x | 8) != 0, 1) \
    M(clear_low, x & ~7, (x >> 3) << 3) \
    M(left_mask, (x << 3) & 7, 0) \
    M(right_mask, ((x & 63) >> 2) & 15, (x & 63) >> 2) \
    M(clear_order, U(x & y) <= U(y), 1) \
    M(set_order, U(x | y) < U(x), 0) \
    M(dividend, U(x) / 7 <= U(x), 1) \
    M(reduced, U(x) % 7 <= U(x), 1) \
    M(no_quotient, (x & 7) / 8, 0) \
    M(unchanged_remainder, (x & 7) % 8, x & 7) \
    M(absorbed, (x == y) | 7, 7) \
    M(discarded, (x < y) >> 1, 0) \
    M(disjoint, (x << 4) & (y & 15), 0) \
    M(double_even, x + x == 7, 0) \
    M(reversed_cancel, x - (x + y), -y) \
    M(predicate_sub, 1 - (x < y), x >= y) \
    M(predicate_toggle, (x < y) ^ 1, x >= y) \
    M(even, x * 6 == 7, 0) \
    M(odd_inverse, x * 3 == 9, x == 3) \
    M(complement_offset, 7 - ~x, x + 8) \
    M(wrapped_interval, U(x + 5) < 5, U(x) >= U(-5)) \
    M(bounded, (x % 7) <= 6, 1) \
    M(predicate_order, (x == y) < 5, 1) \
    M(predicate_inverse, (x < y) < 1, x >= y) \
    M(predicate_identity, (x < y) >= 1, x < y) \
    M(reverse_sum, 7 - (3 - x), x + 4) \
    M(reverse_difference, 7 - (x + 3), 4 - x) \
    M(negate_offset, -(x + 5), -5 - x) \
    M(add_test, x + 5 == 9, x == 4) \
    M(subtract_test, 7 - x != 3, x != 4) \
    M(xor_test, (x ^ 7) == 2, x == 5) \
    M(negated, -x == 5, x == -5) \
    M(complemented, ~x == 0, x == -1) \
    M(reversed_order, ~x < 7, x > -8) \
    M(same_negative, -x != -y, x != y) \
    M(same_complement, ~x < ~y, y < x) \
    M(odd_product, x * 3 == 0, x == 0) \
    M(xor_zero, (x ^ y) == 0, x == y) \
    M(difference_zero, (x - y) != 0, x != y) \
    M(cancel_add, x + y == y, x == 0) \
    M(cancel_sub, x - y == x, y == 0) \
    M(cancel_xor, (x ^ y) != x, y != 0) \
    M(equal_sums, x + z == y + z, x == y) \
    M(equal_differences, z - x == z - y, x == y) \
    M(equal_xors, (x ^ z) != (z ^ y), x != y)

#define DEFINE(name, expr, expected) \
    [[noinline, runtime_only]] global u32 name(u32 x, u32 y, u32 z) { return (u32)(expr); }
RULES(DEFINE)

[[noinline, runtime_only]] global bool full_word(u32 x) {
    return (u64)x == 4294967295u64;
}
[[noinline, runtime_only]] global bool shared(u32 x, u32 y) {
    u32 a = x + y;
    return (a == x) | (a == 9);
}

global i32 test_main() {
    const u32 values[] = {0, 1, 3, 4, 5, 7, 8, 9, 0x7fffffffu32, 0x80000000u32, 0xfffffffbu32, 0xffffffffu32};
    for (u32 i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
        u32 x = values[i];
        if (full_word(x) != (x == 0xffffffffu32)) return 1;
        for (u32 j = 0; j < sizeof(values) / sizeof(values[0]); ++j) {
            u32 y = values[j], z = x ^ y;
#define CHECK(name, expr, expected) if (name(x, y, z) != (u32)(expected)) return 2;
            RULES(CHECK)
            if (shared(x, y) != ((y == 0) | (x + y == 9))) return 3;
        }
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
