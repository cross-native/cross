// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Signs written as shifts and masks, and orders of integers that take two
// registers on some targets.

[[noinline]] global i32 clear_shift(u32 x) { if (x >> 31 == 0) return 5; return 9; }
[[noinline]] global i32 set_shift(u32 x, i32 *done) { if (x >> 31) { done[0] = 1; done[1] = (i32)x; return 5; } return 9; }
[[noinline]] global i32 set_one(u32 x) { return (i32)(x >> 31) == 1 ? 5 : 9; }
[[noinline]] global i32 clear_mask(u32 x) { return (x & 0x80000000) == 0 ? 5 : 9; }
[[noinline]] global i32 set_mask(u32 x) { return (x & 0x80000000) == 0x80000000 ? 5 : 9; }
[[noinline]] global i32 set_copies(i32 x) { return x >> 31 == -1 ? 5 : 9; }
[[noinline]] global i32 clear_wide(u64 x) { return x >> 63 == 0 ? 5 : 9; }
[[noinline]] global i32 set_wide(u64 x, i32 *done) { if (x & 0x8000000000000000) { done[0] = 1; done[1] = 2; return 5; } return 9; }
[[noinline]] global u32 kept_sign(u32 x) { u32 sign = x >> 31; if (sign) return x + sign; return x - 1; }

#define ORDERS(T, name) \
[[noinline]] global i32 less_##name(T a, T b, i32 *done) { if (a < b) { done[0] = 1; done[1] = 2; return 5; } return 9; } \
[[noinline]] global i32 greater_##name(T a, T b) { return a > b ? 5 : 9; } \
[[noinline]] global bool least_##name(T a, T b) { return a <= b; } \
[[noinline]] global bool most_##name(T a, T b) { return a >= b; } \
[[noinline]] global T larger_##name(T a, T b) { return a > b ? a : b; } \
[[noinline]] global T smaller_##name(T a, T b) { return b <= a ? b : a; }
ORDERS(i64, signed)
ORDERS(u64, unsigned)

[[noinline]] global i32 negative(i64 x, i32 *done) { if (x < 0) { done[0] = 1; done[1] = 2; return 5; } return 9; }
[[noinline]] global bool negative_value(i64 x) { return x < 0; }
[[noinline]] global bool above_word(u64 x) { return x > 0xffffffff; }

#define BOUND(T, name, op, c) [[noinline]] global bool name(T x) { return x op c; } \
    [[noinline]] global i32 pick_##name(T x) { return x op c ? 5 : 9; }
#define BOUNDS(T, name, c) BOUND(T, name##_lt, <, c) BOUND(T, name##_le, <=, c) BOUND(T, name##_gt, >, c) BOUND(T, name##_ge, >=, c)
BOUNDS(i64, zero, 0) BOUNDS(i64, minus, -1) BOUNDS(i64, nine, 9) BOUNDS(i64, word, 0xffffffffi64)
BOUNDS(i64, next, 0x100000000i64) BOUNDS(i64, five, -0x500000000i64) BOUNDS(i64, last, 0x7fffffffffffffffi64)
BOUNDS(u64, unine, 9u64) BOUNDS(u64, uword, 0xffffffffu64) BOUNDS(u64, unext, 0x100000000u64)
BOUNDS(u64, utop, 0x8000000000000000u64) BOUNDS(u64, ulast, 0xffffffffffffffffu64)
BOUNDS(u64, uzero, 0u64) BOUNDS(u64, uone, 1u64) BOUNDS(u32, wzero, 0u32) BOUNDS(u32, wone, 1u32)

// These have no sign, so only zero is not above zero.
[[noinline]] global i32 some_byte(u8 x) { return (i32)x > 0 ? 5 : 9; }
[[noinline]] global i32 no_half(u32 x) { return (i32)(x & 0xffff) < 1 ? 5 : 9; }
[[noinline]] global i32 some_high(u32 x) { return (i32)(x >> 3) >= 1 ? 5 : 9; }
[[noinline]] global i32 no_field(u32 x) { return (i32)((x >> 5) & 7) <= 0 ? 5 : 9; }
[[noinline]] global i32 some_wide(u128 x) { return x > (u128)0 ? 5 : 9; }
[[noinline]] global u32 drain(u64 x) {
    u32 n = 0;
    while (x > 0) { x = x & (x - 1); n++; }
    return n;
}

// The remainder loop of remquo.
[[noinline]] global u64 reduce(u64 x, u64 y, i32 n, u32 *quotient) {
    u32 q = 0;
    for (; n > 0; n--) {
        u64 i = x - y;
        if (i >> 63 == 0) { x = i; q++; }
        x <<= 1;
        q <<= 1;
    }
    *quotient = q;
    return x;
}
[[noinline]] global u32 count_down(const u32 *p, i32 n) {
    u32 s = 1;
    for (; n > 0; n--) s = (s << 3) ^ (s >> 5) ^ *p;
    return s;
}
[[noinline]] global u64 twice(u64 x) { return x << 1; }

static u64 values[18] = {
    0, 1, 8, 9, 10, 0x7fffffff, 0x80000000, 0xfffffffe, 0xffffffff, 0x100000000, 0x100000001, 0x500000000,
    0x7fffffffffffffff, 0x8000000000000000, 0xfffffffb00000000, 0xfffffffaffffffff, 0xfffffffffffffffe, 0xffffffffffffffff
};
static i32 order(u32 ah, u32 al, u32 bh, u32 bl, u32 flip) {
    volatile u32 x = ah ^ flip, y = bh ^ flip, lo = al, limit = bl;
    if (x != y) return x < y ? -1 : 1;
    return lo == limit ? 0 : lo < limit ? -1 : 1;
}
static i32 ordered(u64 a, u64 b, bool sign) {
    return order((u32)(a >> 32), (u32)a, (u32)(b >> 32), (u32)b, sign ? 0x80000000 : 0);
}

#define CHECK_BOUND(name, x, o) \
    if (name##_lt(x) != (o < 0) || name##_le(x) != (o <= 0) || name##_gt(x) != (o > 0) || name##_ge(x) != (o >= 0)) return 7; \
    if (pick_##name##_lt(x) != (o < 0 ? 5 : 9) || pick_##name##_le(x) != (o <= 0 ? 5 : 9)) return 8; \
    if (pick_##name##_gt(x) != (o > 0 ? 5 : 9) || pick_##name##_ge(x) != (o >= 0 ? 5 : 9)) return 9;

global i32 test_entry() {
    i32 done[2];
    for (u32 i = 0; i < 18; ++i) {
        const u64 a = values[i];
        const u32 w = (u32)a;
        const bool top = ordered(a, 0, 1) < 0;
        volatile u32 half = w ^ 0x80000000;
        const bool sign = half < 0x80000000;
        if (clear_shift(w) != (sign ? 9 : 5) || set_shift(w, done) != (sign ? 5 : 9)) return 1;
        if (set_one(w) != (sign ? 5 : 9) || clear_mask(w) != (sign ? 9 : 5) || set_mask(w) != (sign ? 5 : 9)) return 2;
        if (set_copies((i32)w) != (sign ? 5 : 9) || kept_sign(w) != (sign ? w + 1 : w - 1)) return 3;
        if (clear_wide(a) != (top ? 9 : 5) || set_wide(a, done) != (top ? 5 : 9)) return 4;
        if (negative((i64)a, done) != (top ? 5 : 9) || negative_value((i64)a) != top) return 5;
        if (above_word(a) != ((u32)(a >> 32) != 0)) return 6;
        i32 o = ordered(a, 0, 1); CHECK_BOUND(zero, (i64)a, o)
        o = ordered(a, (u64)-1i64, 1); CHECK_BOUND(minus, (i64)a, o)
        o = ordered(a, 9, 1); CHECK_BOUND(nine, (i64)a, o)
        o = ordered(a, 0xffffffff, 1); CHECK_BOUND(word, (i64)a, o)
        o = ordered(a, 0x100000000, 1); CHECK_BOUND(next, (i64)a, o)
        o = ordered(a, 0xfffffffb00000000, 1); CHECK_BOUND(five, (i64)a, o)
        o = ordered(a, 0x7fffffffffffffff, 1); CHECK_BOUND(last, (i64)a, o)
        o = ordered(a, 9, 0); CHECK_BOUND(unine, a, o)
        o = ordered(a, 0xffffffff, 0); CHECK_BOUND(uword, a, o)
        o = ordered(a, 0x100000000, 0); CHECK_BOUND(unext, a, o)
        o = ordered(a, 0x8000000000000000, 0); CHECK_BOUND(utop, a, o)
        o = ordered(a, 0xffffffffffffffff, 0); CHECK_BOUND(ulast, a, o)
        o = ordered(a, 0, 0); CHECK_BOUND(uzero, a, o)
        o = ordered(a, 1, 0); CHECK_BOUND(uone, a, o)
        o = order(0, w, 0, 0, 0); CHECK_BOUND(wzero, w, o)
        o = order(0, w, 0, 1, 0); CHECK_BOUND(wone, w, o)
        if (some_byte((u8)w) != ((w & 0xff) != 0 ? 5 : 9) || no_half(w) != ((w & 0xffff) == 0 ? 5 : 9)) return 23;
        if (some_high(w) != ((w & 0xfffffff8) != 0 ? 5 : 9) || no_field(w) != ((w & 0xe0) == 0 ? 5 : 9)) return 24;
        if (some_wide((u128)a) != (a != 0 ? 5 : 9) || some_wide((u128)a << 64) != (a != 0 ? 5 : 9)) return 25;
        u32 bits = 0;
        for (u32 k = 0; k < 64; ++k) bits += (u32)(a >> k) & 1;
        if (drain(a) != bits) return 26;
        for (u32 j = 0; j < 18; ++j) {
            const u64 b = values[j];
            o = ordered(a, b, 1);
            if (less_signed((i64)a, (i64)b, done) != (o < 0 ? 5 : 9) || greater_signed((i64)a, (i64)b) != (o > 0 ? 5 : 9)) return 10;
            if (least_signed((i64)a, (i64)b) != (o <= 0) || most_signed((i64)a, (i64)b) != (o >= 0)) return 11;
            if (larger_signed((i64)a, (i64)b) != (i64)(o > 0 ? a : b) || smaller_signed((i64)a, (i64)b) != (i64)(o >= 0 ? b : a)) return 12;
            o = ordered(a, b, 0);
            if (less_unsigned(a, b, done) != (o < 0 ? 5 : 9) || greater_unsigned(a, b) != (o > 0 ? 5 : 9)) return 13;
            if (least_unsigned(a, b) != (o <= 0) || most_unsigned(a, b) != (o >= 0)) return 14;
            if (larger_unsigned(a, b) != (o > 0 ? a : b) || smaller_unsigned(a, b) != (o >= 0 ? b : a)) return 15;
        }
        volatile u32 carry = w >> 31, upper = (u32)(a >> 32);
        const u64 doubled = twice(a);
        if ((u32)doubled != w * 2 || (u32)(doubled >> 32) != upper * 2 + carry) return 16;
    }
    u32 quotient = 1;
    if (reduce(1000, 300, 0, &quotient) != 1000 || quotient != 0) return 17;
    if (reduce(1000, 300, -4, &quotient) != 1000 || quotient != 0) return 18;
    if (reduce(1000, 300, 1, &quotient) != 1400 || quotient != 2) return 19;
    if (reduce(0x300000001, 0x200000000, 5, &quotient) != 0x20 || quotient != 48) return 20;
    const u32 word = 0x1234567;
    if (count_down(&word, 0) != 1 || count_down(&word, -2147483647 - 1) != 1) return 21;
    if (count_down(&word, 1) != (8 ^ word)) return 22;
    return 0;
}
global i32 test_main() { return test_entry(); }
