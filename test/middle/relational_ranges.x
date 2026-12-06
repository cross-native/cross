// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Narrow operands undergo the usual integer promotions before division.
#define QUOTIENTS(T, CAP) \
[[noinline]] global T rem_##T(T x, T n) { \
    if (x < 0 || n <= 0 || x >= n) return 0; \
    return x % n; \
} \
[[noinline]] global T div_##T(T x, T n) { \
    $::assume(x >= 0 && n > 0 && x < n); \
    return x / n; \
} \
[[noinline]] global T sum_rem_##T(T a, T b, T n) { \
    if (n <= 0 || n > CAP || a < 0 || b < 0 || a >= n || b >= n) return 0; \
    return (a + b) % n; \
} \
[[noinline]] global T sum_div_##T(T a, T b, T n) { \
    $::assume(a >= 0 && b >= 0 && a < n && b < n && n > 0 && n <= CAP); \
    return (a + b) / n; \
}

QUOTIENTS(u8, 128)
QUOTIENTS(i8, 64)
QUOTIENTS(u16, 32768)
QUOTIENTS(i16, 16384)
QUOTIENTS(u32, 0x80000000u32)
QUOTIENTS(i32, 0x40000000i32)
QUOTIENTS(u64, 0x8000000000000000u64)
QUOTIENTS(i64, 0x4000000000000000i64)

[[noinline]] global u32 late_limit(u32 a, u32 b, u32 n) {
    if (a >= n || b >= n || n > 0x80000000u32) return 0;
    return (a + b) % n;
}

[[noinline]] global u32 may_wrap(u32 a, u32 b, u32 n) {
    if (a >= n || b >= n) return 0;
    return (a + b) % n;
}
[[noinline]] global i32 signed_may_wrap(i32 a, i32 b, i32 n) {
    if (a < 0 || b < 0 || a >= n || b >= n) return 0;
    return (a + b) % n;
}
[[noinline]] global i32 signed_domain(i32 x, i32 n) {
    return x / n;
}
[[noinline]] global i32 negative_numerator(i32 x, i32 n) {
    if (n <= 0 || x >= n) return 0;
    return x % n;
}
[[noinline]] global i32 negative_divisor(i32 x, i32 n) {
    if (x < 0 || n >= 0) return 0;
    return x / n;
}
[[noinline]] global u32 conditional_promise(u32 x, u32 n, u32 flag) {
    if (flag) { $::assume(x < n); return x; }
    return x / n;
}
[[noinline]] global u32 may_be_zero(u32 x, u32 n) {
    if (x > n) return 0;
    return x % n;
}
[[noinline]] global u32 inclusive_single(u32 x, u32 n) {
    if (!n || x > n) return 3;
    return x % n;
}
[[noinline]] global u32 positive_offset(u32 x, u32 n) {
    $::assume(n >= 2u32 && n < 0xffffffffu32 && x <= n + 1u32);
    return x / n;
}
[[noinline]] global u32 promised_offset(u32 x, u32 n) {
    $::assume(n > 1u32 && n - 1u32 > x);
    return x % n;
}
[[noinline]] global bool wrapping_offset(u32 x, u32 n) {
    $::assume(x < n - 1u32);
    return x < n;
}
[[noinline]] global i32 signed_offset(i32 x, i32 n) {
    $::assume(n > 1 && x >= 0 && x <= n - 1);
    return x / n;
}
[[noinline]] global u32 promised_local(u32 a, u32 b, u32 n) {
    u32 smaller = a ^ b;
    $::assume(smaller < n);
    return smaller % n;
}
[[noinline]] global u32 exclusive_limit(u32 x, u32 n) {
    if (n == 0 || n > 0x7fffffffu32 || x >= n + n) return 2;
    return x / n;
}
[[noinline]] global u32 inclusive_limit(u32 x, u32 n) {
    if (n == 0 || n > 0x7fffffffu32 || x > n + n) return 3;
    return x / n;
}
[[noinline]] global u32 memory_index(const u32 *state) {
    return (state[0] + state[1]) % state[2];
}
[[noinline]] global bool offset_order(u32 x, u32 n) {
    $::assume(x < n);
    return x + 1u32 <= n;
}
[[noinline]] global u32 offset_element(u32 i, u32 n) {
    if (n < 2 || n > 100) return 0;
    u32 array[n];
    if (i >= n - 1u32) return 0;
    array[i + 1u32] = i;
    return array[i + 1u32];
}
static volatile u32 missed;
[[noinline]] global u32 missed_order(u32 x) {
    ++missed;
    return x;
}
[[noinline]] global u32 ordered_branch(u32 x, u32 n) {
    $::assume(x < n);
    if (x + 1u32 <= n) return x;
    return missed_order(n);
}
[[noinline]] global u32 counted(u32 start, u32 end) {
    u32 acc = 0;
    for (u32 i = start; i < end; ++i) acc += i % end;
    return acc;
}

static volatile u32 bias;
#define CHECK(T, CAP) { \
    T n = (T)(CAP - bias); \
    if (rem_##T(n-1, n) != n-1 || div_##T(n-1, n) != 0 || \
        sum_rem_##T(n-1, 0, n) != n-1 || sum_rem_##T(n-1, 1, n) != 0 || \
        sum_rem_##T(n-1, n-1, n) != n-2 || sum_div_##T(n-1, n-1, n) != 1 || \
        sum_div_##T(n-1, 0, n) != 0) return 1; \
}

global i32 test_entry() {
    CHECK(u8, 128)
    CHECK(i8, 64)
    CHECK(u16, 32768)
    CHECK(i16, 16384)
    CHECK(u32, 0x80000000u32)
    CHECK(i32, 0x40000000i32)
    CHECK(u64, 0x8000000000000000u64)
    CHECK(i64, 0x4000000000000000i64)
    for (u32 n = 1; n < 18; ++n) {
        for (u32 a = 0; a < n; ++a) {
            for (u32 b = 0; b < n; ++b) {
                u32 sum = a + b;
                u32 rem = sum < n ? sum : sum - n;
                if (sum_rem_u8(a, b, n) != rem || sum_rem_i64(a, b, n) != rem ||
                    sum_div_i16(a, b, n) != (u32)(sum >= n) ||
                    sum_div_u64(a, b, n) != (u64)(sum >= n)) return 7;
            }
        }
    }
    if (may_wrap(0xfffffffeu32, 3, 0xffffffffu32) != 1 || signed_may_wrap(4, 3, 6) != 1 ||
        late_limit(0x7fffffffu32, 1, 0x80000000u32) != 0 ||
        late_limit(0x7fffffffu32, 0x7fffffffu32, 0x80000000u32) != 0x7ffffffeu32) return 2;
    if (signed_domain(-7, 3) != -2 || signed_domain(7, -3) != -2 ||
        signed_domain(-2147483647i32 - 1, -2147483647i32 - 1) != 1) return 3;
    if (negative_numerator(-9, 7) != -2 || negative_divisor(9, -4) != -2 ||
        conditional_promise(19, 5, 0) != 3) return 6;
    if (exclusive_limit(13, 7) != 1 || exclusive_limit(14, 7) != 2 ||
        inclusive_limit(14, 7) != 2 || may_be_zero(7, 7) != 0) return 4;
    if (inclusive_single(7, 7) != 0 || inclusive_single(6, 7) != 6 ||
        positive_offset(8, 7) != 1 || positive_offset(6, 7) != 0 || promised_offset(5, 7) != 5 || wrapping_offset(5, 0) ||
        !wrapping_offset(5, 7) || signed_offset(6, 7) != 0 ||
        promised_local(12, 10, 7) != 6) return 8;
    u32 entries[3] = {9, 15, 5};
    if (memory_index(entries) != 4 || !offset_order(0xfffffffeu32, 0xffffffffu32) ||
        offset_element(5, 7) != 5 || offset_element(6, 7) != 0 ||
        counted(4, 8) != 22 || ordered_branch(9, 10) != 9 || missed) return 5;
    return 0;
}
global i32 test_main() { return test_entry(); }
