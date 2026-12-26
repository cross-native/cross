// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void bump(u32 *p, u32 i) { ++p[i]; }
global void drop(u64 *p, u64 i) { --p[i]; }
global void add_byte(u8 *p, u64 i, u8 x) { p[i] += x; }
global void sub_word(u16 *p, u64 i, u16 x) { p[i] -= x; }
global void clear_bits(u16 *p, u64 i, u16 x) { p[i] &= x; }
global void set_bits(u8 *p, u64 i, u8 x) { p[i] |= x; }
global void flip_bits(u64 *p, u64 i, u64 x) { p[i] ^= x; }
global void invert_word(u32 *p, u64 i) { p[i] = ~p[i]; }
global void negate_word(u32 *p, u64 i) { p[i] = -p[i]; }
global void left_pair(u32 *p, u64 i, u32 n) { p[i] <<= n; p[i + 1] <<= 3; }
global void down_signed(i16 *p, u64 i) { p[i] >>= 3; }
global void down_unsigned(u64 *p, u64 i, u32 n) { p[i] >>= n; }
global void down_byte(u8 *p, u64 i) { p[i] >>= 3; }
global void down_word(u16 *p, u64 i, u32 k) { p[i] >>= k; }
global void low_mask(u64 *p, u64 i) { p[i] &= 3; }
global void unsigned_mask(u64 *p, u64 i) { p[i] &= 0x80000003u64; }
global void histogram(u32 *p, u8 *keys, u32 count) {
    for (u32 i = 0; i < count; ++i) p[keys[i]]++;
}
global u32 old_value(u32 *p, u64 i) { return p[i]++; }
global u32 new_value(u32 *p, u64 i) { return ++p[i]; }
global void different(u32 *p, u64 i, u64 j) { p[j] = p[i] + 9; }
global void overlap(u32 *p, u64 i, u32 *q) {
    u32 x = p[i];
    *q = 111;
    p[i] = x + 7;
}
global void double_value(u32 *p, u64 i) { p[i] += p[i]; }
global void wide_shift(u16 *p, u64 i, u32 n) { p[i] = (u16)((u64)p[i] << n); }
global void device(volatile u32 *p, u64 i) { p[i]++; }
global void shared(u32 [[atomic]] *p, u64 i) { p[i]++; }
