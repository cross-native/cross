// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Shifts, masks, and joins that only move the bits of one integer, and the
// counts of variable shifts. test_main returns zero when every function
// agrees with a model that moves one bit at a time.

[[noinline]] global u32 swap_word(u32 a) {
    return a << 24 | (a & 0xff00u32) << 8 | (a >> 8 & 0xff00u32) | a >> 24;
}
[[noinline]] global i32 swap_signed(i32 a) {
    return (a & 0xff) << 24 ^ (a & 0xff00) << 8 ^ (a >> 8 & 0xff00) ^ (a >> 24 & 0xff);
}
[[noinline]] global u32 swap_pairs(u32 a) {
    a = (a & 0x00ff00ffu32) << 8 | (a & 0xff00ff00u32) >> 8;
    return a << 16 | a >> 16;
}
[[noinline]] global u16 swap_half(u16 a) { return (u16)(a << 8 | a >> 8); }
[[noinline]] global u32 swap_low_half(u32 a) { return (a & 0xffu32) << 8 | (a >> 8 & 0xffu32); }
[[noinline]] global u32 swap_half_up(u16 a) { return (u32)(a & 0xff) << 24 | (u32)(a >> 8) << 16; }
[[noinline]] global u64 swap_long(u64 a) {
    return a << 56 | (a & 0xff00u64) << 40 | (a & 0xff0000u64) << 24 | (a & 0xff000000u64) << 8 |
           (a >> 8 & 0xff000000u64) | (a >> 24 & 0xff0000u64) | (a >> 40 & 0xff00u64) | a >> 56;
}
[[noinline]] global u32 swap_upper(u64 a) {
    const u32 h = (u32)(a >> 32);
    return h << 24 | (h & 0xff00u32) << 8 | (h >> 8 & 0xff00u32) | h >> 24;
}
[[noinline]] global u32 swap_loaded(const u32 *p) { return swap_pairs(*p) ^ (*p << 24 | (*p & 0xff00u32) << 8 | (*p >> 8 & 0xff00u32) | *p >> 24); }
[[noinline]] global u32 swap_read(const u32 *p) { return *p << 24 | (*p & 0xff00u32) << 8 | (*p >> 8 & 0xff00u32) | *p >> 24; }
[[noinline]] global void swap_stored(u32 *p, u32 a) { *p = a << 24 | (a & 0xff00u32) << 8 | (a >> 8 & 0xff00u32) | a >> 24; }
// Swaps with a byte that stays, goes, or is zero, and other permutations.
[[noinline]] global u32 swap_colors(u32 a) {
    return (a & 0xff00ff00u32) | (a & 0xffu32) << 16 | (a >> 16 & 0xffu32);
}
[[noinline]] global u32 swap_three(u32 a) { return (a & 0xffu32) << 16 | (a & 0xff00u32) | (a >> 16 & 0xffu32); }
[[noinline]] global u32 swap_each_half(u32 a) { return (a & 0x00ff00ffu32) << 8 | (a & 0xff00ff00u32) >> 8; }
[[noinline]] global u32 turn_bytes(u32 a) { return (a & 0xff000000u32) >> 24 | (a & 0x00ffffffu32) << 8; }
[[noinline]] global u32 rebuild(u32 a) {
    const u32 r = a & 0xffu32, g = a >> 8 & 0xffu32, b = a >> 16 & 0xffu32, x = a >> 24;
    return r | g << 8 | b << 16 | x << 24;
}
// Not permutations: a repeated byte, a lost one, a carry, and a sign.
[[noinline]] global u32 repeat_byte(u32 a) { return a << 24 | (a & 0xffu32) << 16 | (a >> 8 & 0xff00u32) | a >> 24; }
[[noinline]] global u32 odd_shift(u32 a) { return a << 24 | (a & 0xff00u32) << 7 | (a >> 8 & 0xff00u32) | a >> 24; }
[[noinline]] global u32 carries(u32 a) { return (a << 24) + (a & 0xff0000u32) + (a >> 8 & 0xffffu32) + (a << 23); }
[[noinline]] global i32 keeps_sign(i32 a) { return (a & 0xff) << 24 | (a & 0xff00) << 8 | (a >> 8 & 0xff00) | a >> 24; }

[[noinline]] global u32 up_field(u32 a) { return (a >> 5 & 0x1fu32) << 11; }
[[noinline]] global u32 down_field(u32 a) { return (a << 4 & 0xf0u32) >> 2; }
[[noinline]] global i32 signed_field(i32 a) { return (a >> 7 & 0x3f) << 3; }
[[noinline]] global i32 sign_kept(i32 a) { return (a >> 7 & -64) >> 2; }
[[noinline]] global u64 long_field(u64 a) { return (a >> 40 & 0x3ffu64) << 20; }
[[noinline]] global u32 two_fields(u32 a) { return (a >> 5 & 0x1fu32) << 11 | (a & 0x1fu32); }
[[noinline]] global i32 flag_up(u32 a) { return (a & 4u32) != 0 ? 8 : 0; }
[[noinline]] global i32 flag_down(u32 a) { return (a & 0x100u32) != 0 ? 2 : 0; }
[[noinline]] global i32 flag_top(u32 a) { return (a & 0x80000000u32) != 0; }
[[noinline]] global i32 flag_clear(u32 a) { return (a & 4u32) != 0 ? 0 : 8; }
[[noinline]] global i32 flag_mask(u32 a) { return (a & 4u32) != 0 ? -1 : 0; }
[[noinline]] global i32 flag_long(u64 a) { return (a & 0x10000000000u64) != 0 ? 16 : 0; }
[[noinline]] global i32 flag_byte(u8 a) { return (a & 16) != 0 ? 1024 : 0; }
[[noinline]] global i32 is_negative(i32 a) { return a < 0; }
[[noinline]] global i32 negative_mask(i32 a) { return a < 0 ? -1 : 0; }
[[noinline]] global i32 negative_flag(i64 a) { return a < 0 ? 32 : 0; }
[[noinline]] global i32 negated_bit(i32 a) { return -(a >> 3 & 1); }

// A mask or a cast drops the copies of a sign, or needs them.
[[noinline]] global i32 top_byte(i32 a) { return a >> 24 & 0xff; }
[[noinline]] global i32 top_cast(i32 a) { return (u8)(a >> 24); }
[[noinline]] global i32 top_signed(i32 a) { return (i8)(a >> 24); }
[[noinline]] global u32 sign_bit(i32 a) { return (u32)(a >> 31) & 1u32; }
[[noinline]] global i32 upper_half(i32 a) { return a >> 16 & 0xffff; }
[[noinline]] global i32 past_top(i32 a) { return a >> 28 & 0xff; }
[[noinline]] global i32 cast_up(u32 a) { return (i32)(u8)(a >> 16) << 8; }
[[noinline]] global u32 cast_long(u64 a) { return (u32)(u16)(a >> 40) << 4; }
// Bits that are clear already, and the low word of a doubleword.
[[noinline]] global u32 cast_back(u32 a) { return (u8)(a >> 24); }
[[noinline]] global i32 cast_signed(u8 a) { return (i8)(a >> 1); }
[[noinline]] global i32 clear_low(const u8 *p) { return *p & -8; }
[[noinline]] global i32 clear_moved(const u8 *p) { return (*p >> 4 & 15) << 4; }
[[noinline]] global u64 low_word(u64 a) { return a & 0xffffffffu64; }
[[noinline]] global u64 low_product(u64 a, u64 b) { return (a & 0xffffffffu64) * (b & 0xffffffffu64); }
[[noinline]] global i32 low_parts(i32 a, i32 b) { return (b & 0xff) + (a & 0xffff); }
[[noinline]] global u32 low_sum(u64 a, u64 b) { return (u32)a + (u32)b; }
[[noinline]] global u64 join_low(u64 a, u64 b) { return (a & ~0xffffffffu64) | (b & 0xffffffffu64); }
[[noinline]] global u64 join_halves(u32 a, u32 b) { return (u64)a | (u64)b << 32; }
[[noinline]] global u64 join_middle(u64 a, u32 b) { return (a & ~(0xffffffffu64 << 8)) | (u64)b << 8; }
[[noinline]] global i32 cast_twice(i32 a, u8 *p) {
    const u8 top = (u8)(a >> 24);
    *p = top;
    return top;
}

[[noinline]] global u32 left_plain(u32 a, u32 n) { return a << n | a >> (32 - n); }
[[noinline]] global u32 right_plain(u32 a, i32 n) { return a >> n | a << (32 - n); }
[[noinline]] global u32 left_exclusive(u32 a, u32 n) { return a >> (32 - n) ^ a << n; }
[[noinline]] global u32 left_masked(u32 a, i32 n) { return a << (n & 31) | a >> (-n & 31); }
[[noinline]] global u32 right_masked(u32 a, u8 n) { return a >> (n & 31) | a << (32 - n & 31); }
[[noinline]] global u64 left_long(u64 a, i32 n) { return a << (n & 63) | a >> (-n & 63); }
[[noinline]] global u64 right_long(u64 a, u32 n) {
    n &= 63;
    return a >> n | a << (64 - n & 63);
}
[[noinline]] global u32 left_thirteen(u32 a) { return a << 13 ^ a >> 19; }
[[noinline]] global u32 left_five(u32 a) { return (a << 5) + (a >> 27); }
// A count of zero gives the input twice, which only an OR joins to it.
[[noinline]] global u32 not_exclusive(u32 a, i32 n) { return a << (n & 31) ^ a >> (-n & 31); }
[[noinline]] global u32 not_sum(u32 a, i32 n) { return (a << (n & 31)) + (a >> (-n & 31)); }

[[noinline]] global u32 count_masked(u32 a, u32 n) { return a << (n & 31); }
[[noinline]] global i32 count_signed(i32 a, i32 n) { return a >> (n & 31); }
[[noinline]] global u64 count_long(u64 a, i32 n) { return a >> (n & 63); }
[[noinline]] global u32 count_rest(u32 a, u32 n) { return a >> (32 - n); }
[[noinline]] global u64 count_long_rest(u64 a, u32 n) { return a >> (64 - n); }
[[noinline]] global u32 count_past(u32 a, u32 n) { return a << (n - 32); }
[[noinline]] global u32 count_shared(u32 a, u32 n) {
    const u32 left = n & 31;
    return (a << left) + left;
}
[[noinline]] global u32 count_low(u32 a, u32 n) { return a >> (n & 7); }
[[noinline]] global u32 take_bits(const u32 *words, u32 at, u32 n) {
    const u32 word = words[at >> 5] << (at & 31);
    return word >> (32 - n);
}

static u32 failures;
static void expect(bool holds) { failures += holds ? 0u32 : 1u32; }

// The bits of A from FROM up, WIDTH of them, at bit TO; opaque to the optimizer.
[[noinline]] static u64 bits(u64 a, u32 from, u32 width, u32 to) {
    u64 result = 0;
    for (u32 i = 0; i < width; ++i) {
        volatile u32 place = from + i;
        if ((a >> place & 1u64) != 0) result += 1u64 << (to + i);
    }
    return result;
}

[[noinline]] static u64 turned(u64 a, u32 n, u32 width) {
    n %= width;
    return n == 0 ? bits(a, 0, width, 0) : bits(a, 0, width - n, n) + bits(a, width - n, n, 0);
}

[[noinline]] static u64 reversed(u64 a, u32 bytes) {
    u64 result = 0;
    for (u32 i = 0; i < bytes; ++i) result += bits(a, 8 * i, 8, 8 * (bytes - 1 - i));
    return result;
}

global u32 test_main() {
    u64 seed = 0x9e3779b97f4a7c15u64;
    for (u32 round = 0; round < 48; ++round) {
        seed = seed * 6364136223846793005u64 + 1442695040888963407u64;
        const u64 wide = round == 0 ? 0u64 : round == 1 ? 0xffffffffffffffffu64 : seed;
        const u32 a = (u32)(wide >> 32);
        const u32 swapped = (u32)reversed(a, 4);
        expect(swap_word(a) == swapped && (u32)swap_signed((i32)a) == swapped && swap_pairs(a) == swapped);
        expect(swap_half((u16)a) == (u16)reversed(a & 0xffffu32, 2));
        expect(swap_low_half(a) == (u32)reversed(a & 0xffffu32, 2));
        expect(swap_half_up((u16)a) == (u32)reversed(a & 0xffffu32, 2) << 16);
        expect(swap_long(wide) == reversed(wide, 8) && swap_upper(wide) == swapped);
        u32 word = a;
        expect(swap_loaded(&word) == 0 && swap_read(&word) == swapped);
        swap_stored(&word, a);
        expect(word == swapped);
        const u32 middle = (u32)(bits(a, 8, 8, 8) + bits(a, 0, 8, 16) + bits(a, 16, 8, 0));
        expect(swap_three(a) == middle && swap_colors(a) == middle + (u32)bits(a, 24, 8, 24));
        expect(swap_each_half(a) == (u32)(bits(a, 0, 8, 8) + bits(a, 8, 8, 0) + bits(a, 16, 8, 24) + bits(a, 24, 8, 16)));
        expect(turn_bytes(a) == (u32)turned(a, 8, 32) && rebuild(a) == a);
        expect(repeat_byte(a) == (u32)(bits(a, 0, 8, 24) + bits(a, 0, 8, 16) + bits(a, 16, 8, 8) + bits(a, 24, 8, 0)));
        expect(odd_shift(a) == ((u32)(bits(a, 0, 8, 24) + bits(a, 16, 8, 8) + bits(a, 24, 8, 0)) | (u32)bits(a, 8, 8, 15)));
        expect(carries(a) == (u32)(bits(a, 0, 8, 24) + bits(a, 16, 8, 16) + bits(a, 8, 16, 0) + bits(a, 0, 9, 23)));
        const u32 copies = (a >> 31) != 0 ? 0xffffff00u32 : 0u32;
        expect((u32)keeps_sign((i32)a) == ((u32)(bits(a, 0, 8, 24) + bits(a, 8, 8, 16) + bits(a, 16, 8, 8)) |
                                          (u32)bits(a, 24, 8, 0) | copies));

        expect(up_field(a) == (u32)bits(a, 5, 5, 11) && down_field(a) == (u32)bits(a, 0, 4, 2));
        expect((u32)signed_field((i32)a) == (u32)bits(a, 7, 6, 3));
        expect((u32)sign_kept((i32)a) == ((u32)bits(a, 13, 19, 4) | ((a >> 31) != 0 ? 0xff800000u32 : 0u32)));
        expect(long_field(wide) == bits(wide, 40, 10, 20));
        expect(two_fields(a) == (u32)(bits(a, 5, 5, 11) + bits(a, 0, 5, 0)));
        expect(flag_up(a) == (i32)bits(a, 2, 1, 3) && flag_down(a) == (i32)bits(a, 8, 1, 1));
        expect(flag_top(a) == (i32)bits(a, 31, 1, 0) && flag_clear(a) == 8 - (i32)bits(a, 2, 1, 3));
        expect(flag_mask(a) == -(i32)bits(a, 2, 1, 0) && flag_long(wide) == (i32)bits(wide, 40, 1, 4));
        expect(flag_byte((u8)a) == (i32)bits(a, 4, 1, 10));
        expect(is_negative((i32)a) == (i32)bits(a, 31, 1, 0) && negative_mask((i32)a) == -(i32)bits(a, 31, 1, 0));
        expect(negative_flag((i64)wide) == (i32)bits(wide, 63, 1, 5) && negated_bit((i32)a) == -(i32)bits(a, 3, 1, 0));

        const i32 top = (i32)bits(a, 24, 8, 0);
        u8 stored = 0;
        expect(top_byte((i32)a) == top && top_cast((i32)a) == top && cast_twice((i32)a, &stored) == top && stored == (u8)top);
        expect(top_signed((i32)a) == (top ^ 128) - 128 && sign_bit((i32)a) == (u32)bits(a, 31, 1, 0));
        expect(upper_half((i32)a) == (i32)bits(a, 16, 16, 0));
        expect(past_top((i32)a) == (i32)((u32)bits(a, 28, 4, 0) | ((a >> 31) != 0 ? 0xf0u32 : 0u32)));
        expect(cast_up(a) == (i32)bits(a, 16, 8, 8) && cast_long(wide) == (u32)bits(wide, 40, 16, 4));

        const u8 byte = (u8)a;
        expect(cast_back(a) == (u32)top && cast_signed(byte) == (i32)bits(a, 1, 7, 0));
        expect(clear_low(&byte) == (i32)bits(a, 3, 5, 3) && clear_moved(&byte) == (i32)bits(a, 4, 4, 4));
        expect(low_word(wide) == bits(wide, 0, 32, 0) && low_word(~wide) == 0xffffffffu64 - bits(wide, 0, 32, 0));
        expect(low_product(wide, seed) == bits(wide, 0, 32, 0) * bits(seed, 0, 32, 0));
        expect(low_parts((i32)a, (i32)wide) == (i32)(bits(a, 0, 16, 0) + bits(wide, 0, 8, 0)));
        expect(low_sum(wide, seed) == (u32)(bits(wide, 0, 32, 0) + bits(seed, 0, 32, 0)));
        expect(join_low(wide, seed) == bits(wide, 32, 32, 32) + bits(seed, 0, 32, 0));
        expect(join_halves(a, (u32)seed) == bits(a, 0, 32, 0) + bits(seed, 0, 32, 32));
        expect(join_middle(wide, a) == bits(wide, 40, 24, 40) + bits(a, 0, 32, 8) + bits(wide, 0, 8, 0));

        expect(left_thirteen(a) == (u32)turned(a, 13, 32) && left_five(a) == (u32)turned(a, 5, 32));
        for (u32 n = 1; n < 32; ++n) {
            const u32 left = (u32)turned(a, n, 32);
            expect(left_plain(a, n) == left && left_exclusive(a, n) == left);
            expect(right_plain(a, (i32)(32 - n)) == left && count_rest(a, n) == (u32)bits(a, 32 - n, n, 0));
            expect(count_past(a, 32 + n) == (u32)bits(a, 0, 32 - n, n));
        }
        for (u32 n = 1; n < 64; n += 7) expect(count_long_rest(wide, n) == bits(wide, 64 - n, n, 0));
        for (i32 n = -70; n < 70; n += 5) {
            const u32 low = (u32)n & 31, six = (u32)n & 63;
            expect(left_masked(a, n) == (u32)turned(a, low, 32) && right_masked(a, (u8)n) == (u32)turned(a, 32 - low, 32));
            expect(left_long(wide, n) == turned(wide, six, 64) && right_long(wide, (u32)n) == turned(wide, 64 - six, 64));
            const u32 up = (u32)bits(a, 0, 32 - low, low), down = low == 0 ? a : (u32)bits(a, 32 - low, low, 0);
            expect(not_exclusive(a, n) == (up ^ down) && not_sum(a, n) == up + down);
            expect(count_masked(a, (u32)n) == up && count_shared(a, (u32)n) == up + low);
            expect(count_signed((i32)a, n) == (i32)((u32)bits(a, low, 32 - low, 0) |
                                                    ((a >> 31) != 0 && low != 0 ? 0xffffffffu32 << (32 - low) : 0u32)));
            expect(count_long(wide, n) == bits(wide, six, 64 - six, 0));
            expect(count_low(a, (u32)n) == (u32)bits(a, low & 7, 32 - (low & 7), 0));
        }
        const u32 pair[2] = {a, (u32)wide};
        for (u32 at = 0; at < 64; at += 9)
            expect(take_bits(pair, at, 5) == (u32)bits((u64)pair[at / 32] << (at % 32), 27, 5, 0));
    }
    return failures;
}

global u32 test_entry() { return test_main(); }
