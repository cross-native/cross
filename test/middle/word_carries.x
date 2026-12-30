// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define STEPS(T, FIRST, LAST, BORROW, ANY)                                   \
[[noinline]] global T FIRST(T a, T b, T c, T *dst) {                          \
    T s = a + (c & 1), t = s + b;                                           \
    *dst = t;                                                               \
    return (s < a) | (t < s);                                               \
}                                                                            \
[[noinline]] global T LAST(T a, T b, T c, T *dst) {                           \
    T s = a + b, t = s + (c & 1);                                           \
    *dst = t;                                                               \
    return (s < b) | (t < s);                                               \
}                                                                            \
[[noinline]] global T BORROW(T a, T b, T c, T *dst) {                         \
    T s = a - b, t = s - (c & 1);                                           \
    *dst = t;                                                               \
    return (a < b) | (s < (c & 1));                                         \
}                                                                            \
[[noinline]] global T ANY(T a, T b, T c, T *dst) {                            \
    T s = a + c, t = s + b;                                                 \
    *dst = t;                                                               \
    return (s < a) | (t < s);                                               \
}

STEPS(u32, first32, last32, borrow32, any32)
STEPS(u64, first64, last64, borrow64, any64)

[[noinline]] global u128 plus_word(u128 x, u64 y) { return x + y; }
[[noinline]] global u128 minus_word(u128 x, u64 y) { return x - y; }
[[noinline]] global u128 two_words(u128 x, u128 y) { return x + y; }
[[noinline]] global u128 difference(u128 x, u128 y) { return x - y; }

[[noinline]] global u64 debt(u64 x, u64 y, u64 z, u64 carry, u64 *low) {
    u128 t = x - (u128)y * z - carry;
    *low = (u64)t;
    return -(u64)(t >> 64);
}

[[noinline]] global u64 upper_debt(u64 x, u64 y, u64 z, u64 carry, u64 *low) {
    u128 t = x - (u128)y * z - carry;
    *low = (u64)t;
    return (u64)-(t >> 64);
}

[[noinline]] global u128 negate(u128 x) { return -x; }

// The high addition can have a shifted register operand. ADC cannot.
[[noinline]] global u128 shifted(u64 a, u64 b, u64 c, u64 d) {
    u128 x = (u128)a * b;
    u128 y = (u128)c * d;
    return x + (y >> 44);
}

[[noinline]] global u64 accumulate(u64 *r, const u64 *a, i64 n, u64 b) {
    u64 carry = 0;
    for (i64 i = 0; i < n; ++i) {
        u128 t = (u128)a[i] * b + carry + r[i];
        r[i] = (u64)t;
        carry = (u64)(t >> 64);
    }
    return carry;
}

[[noinline]] global u64 deduct(u64 *r, const u64 *a, i64 n, u64 b, u64 carry) {
    for (i64 i = 0; i < n; ++i) {
        u128 t = r[i] - (u128)a[i] * b - carry;
        r[i] = (u64)t;
        carry = -(u64)(t >> 64);
    }
    return carry;
}

global i32 test_entry() {
    u32 p = 0, m = ~0u32;
    u64 q = 0, n = ~0u64;
    if (first32(m, 1, 3, &p) != 1 || p != 1) return 1;
    if (last32(m, 0, 1, &p) != 1 || p != 0) return 2;
    if (borrow32(0, 0, 1, &p) != 1 || p != m) return 3;
    if (any32(m, m, m, &p) != 1 || p != m - 2) return 4;
    if (first64(n, 1, 3, &q) != 1 || q != 1) return 5;
    if (last64(n, 0, 1, &q) != 1 || q != 0) return 6;
    if (borrow64(0, 0, 1, &q) != 1 || q != n) return 7;
    if (any64(n, n, n, &q) != 1 || q != n - 2) return 8;
    u128 high = (u128)1 << 64;
    if (plus_word(n, 1) != high || minus_word(high, 1) != n) return 9;
    if (two_words(high + n, high + 1) != 3 * high) return 10;
    if (difference(2 * high, high + 1) != n) return 11;
    if (debt(4, n, n, n, &q) != n || q != 4) return 12;
    if (debt(0, 1, 2, 1, &q) != 1 || q != n - 2) return 13;
    if (upper_debt(4, n, n, n, &q) != n || q != 4) return 14;
    if (upper_debt(0, 1, 2, 1, &q) != 1 || q != n - 2) return 15;
    if (negate(high) != ((u128)n << 64) || negate(high + 1) != ~high) return 16;
    if (shifted(n, 1, 1u64 << 63, 1u64 << 63) != ((u128)1 << 82) + n) return 17;
    // The input and the destination can be the same array.
    u64 v[3] = {n, 0, 5};
    if (accumulate(v, v, 3, n) != 5 || v[0] || v[1] != n || v[2]) return 18;
    u64 w[3] = {n, 0, 5};
    if (deduct(w, w, 3, n, 0) != 5 || w[0] != n - 1 || w[1] != 2 || w[2] != 9) return 19;
    return 0;
}

global i32 test_main() { return test_entry(); }
