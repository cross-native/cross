// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep each comparison independent so a remainder really has a single use.
#define CASES(X) \
    X(u32, 3u32, 0u32, 1) X(u32, 6u32, 5u32, 2) X(u32, 6u32, 0u32, 3) \
    X(u32, 7u32, 7u32, 4) X(u32, 10u32, 9u32, 5) X(u32, 1u32, 0u32, 6) \
    X(u32, 0xffffffffu32, 0u32, 7) X(u32, 0xffffffffu32, 0xfffffffeu32, 8) \
    X(u32, 8u32, 7u32, 9) X(u32, 0x80000000u32, 0u32, 10) \
    X(i32, 3, 0, 11) X(i32, -3, 0, 12) X(i32, -6, -5, 13) X(i32, 6, 5, 14) \
    X(i32, 6, 0, 15) X(i32, -6, -6, 16) X(i32, -8, 0, 17) X(i32, 8, -1, 18) \
    X(i32, (i32)0x80000000u32, 0, 19) X(i32, 0x7fffffff, 0, 20) \
    X(u64, 7u64, 0u64, 21) X(u64, 10u64, 9u64, 22) X(u64, 3u64, 4u64, 23) \
    X(u64, 0xffffffffffffffffu64, 0u64, 24) X(u64, 24u64, 0u64, 25) \
    X(i64, -3i64, 0i64, 26) X(i64, 10i64, -9i64, 27) X(i64, -10i64, 9i64, 28) \
    X(i64, 0x7fffffffffffffffi64, 0i64, 29) X(i64, (i64)0x8000000000000000u64, 0i64, 30) \
    X(u32, 0xc0000000u32, 0u32, 31) X(i32, 3, (i32)0x80000000u32, 32) \
    X(i32, 1, 0, 33) X(u64, 0xc000000000000000u64, 0xbfffffffffffffffu64, 34) \
    X(i64, -7i64, -6i64, 35) X(i32, -2147483647, 2147483646, 36)

#define DEFINE(T, D, C, N) \
    [[noinline]] global bool equal_##N(in T x) { return x % D == C; } \
    [[noinline]] global bool unequal_##N(in T x) { return C != x % D; } \
    global volatile T divisor_##N = D;
CASES(DEFINE)

[[noinline]] global bool minus_one(in i32 x) { return x % -1 == 0; }

[[noinline]] global u32 shared(in u32 x) {
    u32 r = x % 7u32;
    return r == 3u32 ? x / 7u32 : r;
}

[[noinline]] global i64 half(in i64 hi, in i64 lo) {
    if (lo < hi) return (hi - lo) / 2i64;
    return -1i64;
}

[[noinline]] global i32 quarter(in i32 x) {
    if (x >= 0) return x / 4;
    return -1;
}

[[noinline]] global i64 unguarded(in i64 hi, in i64 lo) {
    return (hi - lo) / 2i64;
}

[[noinline]] global bool check_words(in u64 a, in u64 b, in u64 q, in u64 r) {
    return a / b == q && a % b == r;
}

#if $::has_feature($::feature::integer128)
[[noinline]] global u128 digit(in u128 a, in u64 b) { return a / (u128)b; }
[[noinline]] global u128 both(in u128 a, in u64 b) {
    return a / (u128)b ^ (a % (u128)b);
}
[[noinline]] global u128 full(in u128 a, in u128 b) { return a / b; }
[[noinline]] global u128 masked(in u128 a, in u128 b) {
    return a % (b & 0xffffffffffffffffu128);
}
[[noinline]] global i128 signed_digit(in i128 a, in u64 b) { return a / (i128)b; }
#endif

global const u64 values[] = {
    0u64, 1u64, 2u64, 3u64, 5u64, 6u64, 7u64, 8u64, 9u64, 10u64,
    0x7ffffffdu64, 0x7ffffffeu64, 0x7fffffffu64, 0x80000000u64, 0x80000001u64,
    0xc0000000u64, 0xfffffffeu64, 0xffffffffu64, 0x100000000u64, 0x100000001u64,
    0x7ffffffffffffffeu64, 0x7fffffffffffffffu64, 0x8000000000000000u64,
    0x8000000000000001u64, 0xfffffffffffffffeu64, 0xffffffffffffffffu64
};

#define CHECK(T, D, C, N) \
    { T x = (T)sample; bool reference = x % divisor_##N == C; \
      if (equal_##N(x) != reference || unequal_##N(x) == reference) return N; }

global u32 test_entry() {
#ifdef WRAP
    if (half(0x7fffffffffffffffi64, -4i64) != -4611686018427387902i64) return 40;
#endif
    if (half(13i64, -8i64) != 10i64 || half(9i64, 9i64) != -1i64 ||
        unguarded(-11i64, 2i64) != -6i64 || quarter(19) != 4 || quarter(-1) != -1)
        return 41;
    if (!check_words(0xffffffffu64, 2u64, 0x7fffffffu64, 1u64) ||
        !check_words(0xffffffffu64, 0xffffffffu64, 1u64, 0u64) ||
        !check_words(0x100000000u64, 3u64, 0x55555555u64, 1u64) ||
        !check_words(0xffffffffu64, 0x100000000u64, 0u64, 0xffffffffu64) ||
        !check_words(0x300000005u64, 0x100000001u64, 3u64, 2u64))
        return 42;
#if $::has_feature($::feature::integer128)
    u128 high = 1u128 << 64;
    if (digit(high * 9u128 + 5u128, 3u64) != high * 3u128 + 1u128 ||
        both(high * 9u128 + 5u128, 3u64) != high * 3u128 + 3u128 ||
        masked(high * 9u128 + 5u128, high + 3u128) != 2u128 ||
        signed_digit(-((i128)high * 9i128 + 5i128), 3u64) != -((i128)high * 3i128 + 1i128) ||
        full(high * 9u128 + 5u128, high + 1u128) != 8u128) return 43;
#endif
    u64 state = 3u64;
    for (u32 i = 0u32; i < 256u32; i++) {
        state = state * 6364136223846793005u64 + 1u64;
        u64 sample = i < 26u32 ? values[i] : state;
        CASES(CHECK)
        u32 x = (u32)sample;
        if (x != 0x80000000u32 && !minus_one((i32)x)) return 37;
        u32 d = (u32)divisor_4;
        if (shared(x) != (x % d == 3u32 ? x / d : x % d)) return 44;
    }
    return 0u32;
}
global u32 test_main() { return test_entry(); }
