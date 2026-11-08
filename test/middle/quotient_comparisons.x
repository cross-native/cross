// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Comparisons of a quotient by a constant with a constant, of a signed
// remainder by a power of two with a constant, and digit loops that divide
// by ten until the quotient is zero must agree with the same operations on
// a divisor read from a volatile object, which the compiler cannot see.

// The comparisons of Q with K, as bits: in the type's own order, with the
// constant on either side, and in unsigned (UT) and signed (ST) order.
#define COMPARISONS(UT, ST, Q, K) \
    (((Q) == (K) ? 0x001u32 : 0u32) | ((Q) != (K) ? 0x002u32 : 0u32) | \
     ((Q) < (K) ? 0x004u32 : 0u32) | ((Q) <= (K) ? 0x008u32 : 0u32) | \
     ((Q) > (K) ? 0x010u32 : 0u32) | ((Q) >= (K) ? 0x020u32 : 0u32) | \
     ((K) < (Q) ? 0x040u32 : 0u32) | ((K) >= (Q) ? 0x080u32 : 0u32) | \
     ((UT)(Q) < (UT)(K) ? 0x100u32 : 0u32) | \
     ((UT)(Q) >= (UT)(K) ? 0x200u32 : 0u32) | \
     ((ST)(Q) <= (ST)(K) ? 0x400u32 : 0u32) | \
     ((ST)(Q) > (ST)(K) ? 0x800u32 : 0u32))
#define OFFSET(UT, Q, K) ((UT)(Q) - (UT)1u8 < (UT)(K) ? 1u32 : 0u32)

// The tests of one quotient, of a quotient that only one comparison reads,
// and of a quotient offset by a constant.
#define DEFINE_QUOTIENT(T, UT, ST, D, K, CODE) \
    [[noinline]] global u32 compare_##CODE(in T x) { \
        T q = x / (D); \
        return COMPARISONS(UT, ST, q, (T)(K)); \
    } \
    [[noinline]] global u32 equal_##CODE(in T x) { \
        return x / (D) == (T)(K) ? 1u32 : 0u32; \
    } \
    [[noinline]] global u32 differ_##CODE(in T x) { \
        return x / (D) != (T)(K) ? 1u32 : 0u32; \
    } \
    [[noinline]] global u32 offset_##CODE(in T x) { \
        return OFFSET(UT, x / (D), K); \
    }

// Type, its unsigned and signed types, divisor, constant, and a code that
// names a failure.
#define QUOTIENTS(X) \
    X(u32, u32, i32, 1u32, 7u32, 101) X(u32, u32, i32, 3u32, 0u32, 102) \
    X(u32, u32, i32, 10u32, 0u32, 103) X(u32, u32, i32, 10u32, 1u32, 104) \
    X(u32, u32, i32, 10u32, 9u32, 105) X(u32, u32, i32, 10u32, 429496729u32, 106) \
    X(u32, u32, i32, 10u32, 429496730u32, 107) \
    X(u32, u32, i32, 10u32, 0xffffffffu32, 108) \
    X(u32, u32, i32, 60u32, 59u32, 109) X(u32, u32, i32, 3600u32, 2u32, 110) \
    X(u32, u32, i32, 0x80000001u32, 0u32, 111) \
    X(u32, u32, i32, 0x80000001u32, 1u32, 112) \
    X(u32, u32, i32, 0xffffffffu32, 1u32, 113) \
    X(u8, u8, i8, 10u8, 25u8, 114) X(u8, u8, i8, 3u8, 0x55u8, 115) \
    X(u16, u16, i16, 1000u16, 65u16, 116) X(u16, u16, i16, 7u16, 0u16, 117) \
    X(u64, u64, i64, 10u64, 0u64, 118) X(u64, u64, i64, 10u64, 3u64, 119) \
    X(u64, u64, i64, 1000000007u64, 18446744073u64, 120) \
    X(i32, u32, i32, 1i32, -5i32, 201) X(i32, u32, i32, 2i32, 0i32, 202) \
    X(i32, u32, i32, 10i32, 0i32, 203) X(i32, u32, i32, 10i32, 1i32, 204) \
    X(i32, u32, i32, 10i32, -1i32, 205) X(i32, u32, i32, 10i32, 214748364i32, 206) \
    X(i32, u32, i32, 10i32, -214748364i32, 207) \
    X(i32, u32, i32, 10i32, 214748365i32, 208) \
    X(i32, u32, i32, 10i32, -214748365i32, 209) \
    X(i32, u32, i32, 7i32, 0x7fffffffi32, 210) \
    X(i32, u32, i32, 7i32, (i32)0x80000000u32, 211) \
    X(i32, u32, i32, 0x7fffffffi32, -1i32, 212) \
    X(i32, u32, i32, 0x7fffffffi32, 0i32, 213) \
    X(i8, u8, i8, 10i8, -12i8, 214) X(i8, u8, i8, 3i8, 0i8, 215) \
    X(i16, u16, i16, 100i16, 327i16, 216) X(i16, u16, i16, 100i16, -1i16, 217) \
    X(i64, u64, i64, 10i64, 0i64, 218) X(i64, u64, i64, 10i64, -3i64, 219) \
    X(i64, u64, i64, 1000000007i64, -9223372036i64, 220)

QUOTIENTS(DEFINE_QUOTIENT)

// Signed remainders by powers of two compared with constants for equality,
// including constants that no remainder equals.
#define DEFINE_REMAINDER(T, D, K, CODE) \
    [[noinline]] global u32 remainder_##CODE(in T x) { \
        return x % (D) == (T)(K) ? 1u32 : 0u32; \
    } \
    [[noinline]] global u32 unequal_##CODE(in T x) { \
        return x % (D) != (T)(K) ? 1u32 : 0u32; \
    }

#define REMAINDERS(X) \
    X(i32, 2i32, 0i32, 301) X(i32, 2i32, 1i32, 302) X(i32, 2i32, -1i32, 303) \
    X(i32, 8i32, 3i32, 304) X(i32, 8i32, -3i32, 305) \
    X(i32, 8i32, 7i32, 306) X(i32, 8i32, -7i32, 307) \
    X(i32, 8i32, 8i32, 308) X(i32, 8i32, -8i32, 309) \
    X(i32, 0x40000000i32, 0i32, 310) X(i32, 0x40000000i32, -1i32, 311) \
    X(i8, 4i8, -2i8, 312) X(i8, 64i8, 63i8, 313) \
    X(i16, 16i16, 0i16, 314) X(i16, 16i16, -15i16, 315) \
    X(i64, 2i64, -1i64, 316) X(i64, 1024i64, 1000i64, 317) \
    X(i64, 0x4000000000000000i64, -1i64, 318)

REMAINDERS(DEFINE_REMAINDER)

global volatile u8 divisor_u8 = 1u8;
global volatile i8 divisor_i8 = 1i8;
global volatile u16 divisor_u16 = 1u16;
global volatile i16 divisor_i16 = 1i16;
global volatile u32 divisor_u32 = 1u32;
global volatile i32 divisor_i32 = 1i32;
global volatile u64 divisor_u64 = 1u64;
global volatile i64 divisor_i64 = 1i64;

// Truncation to each width turns these into that width's boundary values.
global u64 sample_table[24] = {
    0u64, 1u64, 2u64, 9u64, 10u64, 11u64, 0x7fu64, 0x80u64, 0xffu64,
    0x7fffu64, 0x8000u64, 0xffffu64, 0x7fffffffu64, 0x80000000u64,
    0x80000001u64, 0xfffffffeu64, 0xffffffffu64, 0x100000000u64,
    0x7fffffffffffffffu64, 0x8000000000000000u64, 0x8000000000000001u64,
    0xfffffffffffffffeu64, 0xffffffffffffffffu64, 0xdeadbeefcafebabeu64,
};

// The table, then values around the dividends whose quotient is K, -K,
// K + 1, and K - 1.
global u64 sample(in u32 index, in u64 divisor, in u64 constant) {
    if (index < 24u32) return sample_table[index];
    u32 near = (index - 24u32) / 9u32;
    u64 offset = (u64)((index - 24u32) % 9u32) - 4u64;
    u64 quotient = constant;
    if (near == 1u32) quotient = 0u64 - constant;
    if (near == 2u32) quotient = constant + 1u64;
    if (near == 3u32) quotient = constant - 1u64;
    u64 base = quotient * divisor;
    if (offset == 0u64 - 4u64) return base - divisor - 1u64;
    if (offset == 0u64 - 3u64) return base - divisor;
    if (offset == 4u64) return base + divisor;
    if (offset == 3u64) return base + divisor - 1u64;
    return base + offset;
}

global u32 sample_count = 60u32;

#define CHECK_QUOTIENT(T, UT, ST, D, K, CODE) \
    divisor_##T = (D); \
    for (u32 index = 0u32; index < sample_count; index++) { \
        T d = divisor_##T; \
        T x = (T)sample(index, (u64)(D), (u64)(T)(K)); \
        T q = x / d; \
        if (compare_##CODE(x) != COMPARISONS(UT, ST, q, (T)(K))) { \
            return CODE; \
        } \
        if (equal_##CODE(x) != (q == (T)(K) ? 1u32 : 0u32)) { \
            return CODE + 1000; \
        } \
        if (differ_##CODE(x) != (q != (T)(K) ? 1u32 : 0u32)) { \
            return CODE + 2000; \
        } \
        if (offset_##CODE(x) != OFFSET(UT, q, K)) return CODE + 3000; \
    }

#define CHECK_REMAINDER(T, D, K, CODE) \
    divisor_##T = (D); \
    for (u32 index = 0u32; index < sample_count; index++) { \
        T d = divisor_##T; \
        T x = (T)sample(index, (u64)(D), (u64)(T)(K)); \
        T r = x % d; \
        if (remainder_##CODE(x) != (r == (T)(K) ? 1u32 : 0u32)) return CODE; \
        if (unequal_##CODE(x) != (r != (T)(K) ? 1u32 : 0u32)) { \
            return CODE + 1000; \
        } \
    }

// One function per case keeps unoptimized frames small.
#define DEFINE_QUOTIENT_CHECK(T, UT, ST, D, K, CODE) \
    [[noinline]] global u32 check_##CODE() { \
        CHECK_QUOTIENT(T, UT, ST, D, K, CODE) return 0u32; \
    }
#define DEFINE_REMAINDER_CHECK(T, D, K, CODE) \
    [[noinline]] global u32 check_##CODE() { \
        CHECK_REMAINDER(T, D, K, CODE) return 0u32; \
    }
QUOTIENTS(DEFINE_QUOTIENT_CHECK)
REMAINDERS(DEFINE_REMAINDER_CHECK)
#define CALL_QUOTIENT_CHECK(T, UT, ST, D, K, CODE) \
    if (check_##CODE() != 0u32) return check_##CODE();
#define CALL_REMAINDER_CHECK(T, D, K, CODE) \
    if (check_##CODE() != 0u32) return check_##CODE();

// Decimal digits, least significant first: a do-while loop whose exit
// tests the quotient by ten.
[[noinline]] global u32 digits32(in u8 *text, in u32 value) {
    u32 count = 0u32;
    do {
        text[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value != 0u32);
    return count;
}
[[noinline]] global u32 digits64(in u8 *text, in u64 value) {
    u32 count = 0u32;
    do {
        text[count] = (u8)('0' + value % 10u64);
        value = value / 10u64;
        ++count;
    } while (value != 0u64);
    return count;
}
// The digits until two remain: the test compares the value before its
// division with 1000.
[[noinline]] global u32 pairs32(in u8 *text, in u32 value) {
    u32 count = 0u32;
    do {
        text[count] = (u8)('0' + value % 10u32);
        value = value / 10u32;
        ++count;
    } while (value >= 100u32);
    return count;
}
// A signed value's digits, from remainders toward zero.
[[noinline]] global u32 signed_digits(in u8 *text, in i32 value) {
    u32 count = 0u32;
    do {
        i32 digit = value % 10i32;
        text[count] = (u8)('0' + (digit < 0i32 ? -digit : digit));
        value = value / 10i32;
        ++count;
    } while (value != 0i32);
    return count;
}
// How many digits a value has, counted while it stays at least ten.
[[noinline]] global u32 digit_count(in u32 value) {
    u32 count = 1u32;
    while (value / 10u32 != 0u32) {
        value = value / 10u32;
        ++count;
    }
    return count;
}

static u8 text[24];
static u8 expected[24];

[[noinline]] static u32 reference64(in u64 value) {
    u64 ten = divisor_u64;
    u32 count = 0u32;
    do {
        expected[count] = (u8)('0' + value % ten);
        value = value / ten;
        ++count;
    } while (value != 0u64);
    return count;
}

[[noinline]] static u32 reference_signed(in i32 value) {
    i32 ten = divisor_i32;
    u32 count = 0u32;
    do {
        i32 digit = value % ten;
        expected[count] = (u8)('0' + (digit < 0i32 ? -digit : digit));
        value = value / ten;
        ++count;
    } while (value != 0i32);
    return count;
}

static u32 same_text(in u32 count) {
    for (u32 k = 0u32; k < count; ++k) {
        if (text[k] != expected[k]) return 0u32;
    }
    return 1u32;
}

// Every digit count of both widths, each count's smallest and largest
// value, zero, and each type's limits.
[[noinline]] static u32 check_digits() {
    divisor_u64 = 10u64;
    divisor_i32 = 10i32;
    u64 power = 1u64;
    for (u32 digits = 1u32; digits <= 20u32; ++digits) {
        u64 low = digits == 1u32 ? 0u64 : power;
        u64 high = digits == 20u32 ? 0xffffffffffffffffu64
                                   : power * 10u64 - 1u64;
        for (u32 side = 0u32; side < 2u32; ++side) {
            u64 value = side == 0u32 ? low : high;
            u32 count = reference64(value);
            if (count != digits) return 401;
            if (digits64(text, value) != count || same_text(count) == 0u32) {
                return 402;
            }
            if (value <= 0xffffffffu64) {
                if (digits32(text, (u32)value) != count ||
                    same_text(count) == 0u32) {
                    return 403;
                }
                if (digit_count((u32)value) != count) return 404;
                const u32 pairs = count > 2u32 ? count - 2u32 : 1u32;
                if (pairs32(text, (u32)value) != pairs || same_text(pairs) == 0u32) {
                    return 409;
                }
            }
            if (value <= 0x7fffffffu64) {
                i32 positive = (i32)value;
                if (signed_digits(text, positive) != reference_signed(positive) ||
                    same_text(count) == 0u32) {
                    return 405;
                }
                i32 negative = -positive;
                if (signed_digits(text, negative) != reference_signed(negative) ||
                    same_text(count) == 0u32) {
                    return 406;
                }
            }
        }
        power = power * 10u64;
    }
    if (digits32(text, 0xffffffffu32) != 10u32 ||
        digit_count(0xffffffffu32) != 10u32) {
        return 407;
    }
    i32 minimum = (i32)0x80000000u32;
    if (signed_digits(text, minimum) != reference_signed(minimum) ||
        same_text(10u32) == 0u32) {
        return 408;
    }
    return 0u32;
}

global u32 test_entry() {
    QUOTIENTS(CALL_QUOTIENT_CHECK)
    REMAINDERS(CALL_REMAINDER_CHECK)
    return check_digits();
}
global u32 test_main() { return test_entry(); }
