// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cstdint>

extern "C" {
void bump(uint32_t*, uint32_t);
void drop(uint64_t*, uint64_t);
void add_byte(uint8_t*, uint64_t, uint8_t);
void sub_word(uint16_t*, uint64_t, uint16_t);
void clear_bits(uint16_t*, uint64_t, uint16_t);
void set_bits(uint8_t*, uint64_t, uint8_t);
void flip_bits(uint64_t*, uint64_t, uint64_t);
void invert_word(uint32_t*, uint64_t);
void negate_word(uint32_t*, uint64_t);
void left_pair(uint32_t*, uint64_t, uint32_t);
void down_signed(int16_t*, uint64_t);
void down_unsigned(uint64_t*, uint64_t, uint32_t);
void down_byte(uint8_t*, uint64_t);
void down_word(uint16_t*, uint64_t, uint32_t);
void low_mask(uint64_t*, uint64_t);
void unsigned_mask(uint64_t*, uint64_t);
void histogram(uint32_t*, uint8_t*, uint32_t);
uint32_t old_value(uint32_t*, uint64_t);
uint32_t new_value(uint32_t*, uint64_t);
void different(uint32_t*, uint64_t, uint64_t);
void overlap(uint32_t*, uint64_t, uint32_t*);
void double_value(uint32_t*, uint64_t);
void wide_shift(uint16_t*, uint64_t, uint32_t);
void device(uint32_t*, uint64_t);
void shared(uint32_t*, uint64_t);
int cmp_value(int32_t*, int64_t, int32_t);
int cmp_zero(int32_t*, int64_t);
int cmp_less(int32_t*, int64_t, int32_t);
int cmp_field(int32_t*, int32_t);
int cmp_mask(uint16_t*, int64_t);
int cmp_byte(uint8_t*, int64_t);
int cmp_volatile(int32_t*, int64_t);
int cmp_alias(int32_t*, int64_t, int32_t*);
uint64_t partition(uint64_t*, uint64_t, uint64_t);
int cmp_multiple(int32_t*, int64_t, int32_t);
}

int main() {
    uint8_t a[] = {7, 254, 33};
    uint16_t b[] = {12, 3, 45};
    uint32_t c[] = {5, 0xffffffff, 9, 23};
    uint64_t d[] = {1, 0, 3};
    int16_t e[] = {-1, -71, 2};
    bump(c, 1);
    drop(d, 1);
    assert(!c[1] && d[1] == UINT64_MAX);
    add_byte(a, 1, 5);
    set_bits(a, 1, 128);
    sub_word(b, 1, 9);
    clear_bits(b, 1, 0x813f);
    assert(a[0] == 7 && a[1] == 131 && a[2] == 33);
    assert(b[0] == 12 && b[1] == 0x813a && b[2] == 45);
    down_byte(a, 1);
    down_word(b, 1, 4);
    assert(a[1] == 16 && b[1] == 0x813);
    down_word(b, 1, 20);
    assert(!b[1]);
    b[1] = 1;
    uint64_t masks[] = {9, UINT64_MAX, UINT64_MAX};
    low_mask(masks, 1);
    unsigned_mask(masks, 2);
    assert(masks[0] == 9 && masks[1] == 3 && masks[2] == 0x80000003ULL);
    wide_shift(b, 1, 32);
    assert(!b[1]);
    flip_bits(d, 1, 0x4000000000000000ULL);
    down_unsigned(d, 1, 60);
    down_signed(e, 1);
    assert(d[1] == 11 && e[1] == -9 && e[2] == 2);
    invert_word(c, 1);
    negate_word(c, 1);
    left_pair(c, 1, 5);
    assert(c[1] == 32 && c[2] == 72 && c[3] == 23);
    uint8_t keys[] = {1, 0, 1, 2, 1};
    histogram(c, keys, 5);
    assert(c[0] == 6 && c[1] == 35 && c[2] == 73);
    assert(old_value(c, 1) == 35 && new_value(c, 1) == 37);
    different(c, 1, 2);
    assert(c[2] == 46);
    overlap(c, 1, c + 1);
    overlap(c, 2, c + 3);
    assert(c[1] == 44 && c[2] == 53 && c[3] == 111);
    double_value(c, 2);
    device(c, 2);
    shared(c, 2);
    assert(c[2] == 108);
    int32_t f[] = {8, 0, -9, 4, 3, 65};
    assert(cmp_value(f, 2, -9) == 1 && cmp_value(f, 1, -9) == 2);
    assert(cmp_zero(f, 1) == 1 && cmp_zero(f, 2) == 2);
    assert(cmp_less(f, 2, -10) == 1 && cmp_less(f, 2, 1) == 2);
    assert(cmp_field(f, 65) == 1 && cmp_field(f, 0) == 2);
    b[1] = 256;
    assert(cmp_mask(b, 1) == 1 && cmp_mask(b, 0) == 2);
    assert(cmp_byte(a, 0) == 2 && cmp_byte(keys, 1) == 2);
    assert(cmp_volatile(f, 1) == 1 && cmp_alias(f, 1, f + 1) == 1 && f[1] == 23);
    uint64_t table[] = {1, 10, 10, 11, 20, UINT64_MAX};
    assert(partition(table, 0, 1) == 0 && partition(table, 6, 10) == 1);
    assert(partition(table, 6, 0) == 0 && partition(table, 6, 12) == 4);
    assert(partition(table, 6, UINT64_MAX) == 5 && partition(table, 4, 11) == 3);
    assert(cmp_multiple(f, 2, 7) == -9 && cmp_multiple(f, 2, -9) == 1);
}
