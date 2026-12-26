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

global i32 cmp_value(i32 *p, i64 i, i32 x) { return p[i] == x ? 1 : 2; }
global i32 cmp_zero(i32 *p, i64 i) { return p[i] == 0 ? 1 : 2; }
global i32 cmp_less(i32 *p, i64 i, i32 x) { return x < p[i] ? 1 : 2; }
global i32 cmp_field(i32 *p, i32 x) { return p[5] == x ? 1 : 2; }
global i32 cmp_mask(u16 *p, i64 i) { return (p[i] & 768) ? 1 : 2; }
global i32 cmp_byte(u8 *p, i64 i) { return (p[i] & 8) ? 1 : 2; }
global i32 cmp_volatile(volatile i32 *p, i64 i) { return p[i] == 0 ? 1 : 2; }
global i32 cmp_alias(i32 *p, i64 i, i32 *q) { i32 x=p[i]; *q=23; return x == 0 ? 1 : 2; }
global u64 partition(u64 *values, u64 size, u64 key) {
    u64 start = 0;
    while (start < size) {
        u64 pos = start + ((size - start) >> 1);
        if (values[pos] < key) start = pos + 1;
        else size = pos;
    }
    return start;
}
global i32 cmp_multiple(i32 *p, i64 i, i32 x) { i32 y=p[i]; return y == x ? 1 : y; }

struct Bank { u32 head[53]; u32 words[16]; };
global void count_word(struct Bank *p, u16 i) { ++p->words[i]; }
global u32 read_word(struct Bank *p, u16 i) { return p->words[i]; }
global void update_pair(struct Bank *p, u64 i, u64 j) { ++p->words[i]; p->words[j] += 4; }
global u32 *also_address(struct Bank *p, u64 i) { ++p->words[i]; return p->words; }
global void update_selected(u32 *p, u64 i, u64 j) { p[i+53] = p[j+53] + 3; }

struct Cells { u32 prefix[53]; u32 data[12]; };
global u32 poll(struct Cells *p) { return $::atomic_load((u32 [[atomic]] *)&p->data[2], $::memory::relaxed); }
global void publish(struct Cells *p, u64 i, u32 x) { $::atomic_store((u32 [[atomic]] *)&p->data[i], x, $::memory::release); }
global u32 read_at(struct Cells *p, u64 i) { return $::atomic_load((u32 [[atomic]] *)&p->data[i], $::memory::acquire); }
global u32 twice(u32 [[atomic]] *p) {
    u32 x = $::atomic_load(p, $::memory::relaxed);
    u32 y = $::atomic_load(p, $::memory::relaxed);
    return x + y;
}
global void ordered(u32 [[atomic]] *p, u32 v) {
    $::atomic_store(p, v, $::memory::relaxed);
    $::atomic_store(p, v, $::memory::release);
    $::atomic_load(p, $::memory::relaxed);
}
global i32 observed(u32 [[atomic]] *p, u64 i) {
    return $::atomic_load(p+i, $::memory::acquire) == 0 ? 1 : 2;
}
global void seq(u32 [[atomic]] *p, u32 v) { $::atomic_store(p, v, $::memory::seq_cst); }
global u8 small(u8 [[atomic]] *p, u8 v) {
    $::atomic_store(p, v, $::memory::relaxed);
    return $::atomic_load(p, $::memory::acquire);
}
global u16 half(volatile u16 [[atomic]] *p, u16 v) {
    $::atomic_store(p, v, $::memory::release);
    return $::atomic_load(p, $::memory::relaxed);
}
global u64 big(u64 [[atomic]] *p, u64 v) {
    $::atomic_store(p, v, $::memory::release);
    return $::atomic_load(p, $::memory::seq_cst);
}
global f64 floating(f64 [[atomic]] *p, f64 v) {
    $::atomic_store(p, v, $::memory::release);
    return $::atomic_load(p, $::memory::acquire);
}
global void fetch_unused(u32 [[atomic]] *p, u32 v) { $::atomic_fetch_add(p, v, $::memory::relaxed); }
global u32 fetch_used(u32 [[atomic]] *p, u32 v) { return $::atomic_fetch_add(p, v, $::memory::relaxed); }
global void other_updates(u32 [[atomic]] *p, u32 v) {
    $::atomic_fetch_sub(p, v, $::memory::release);
    $::atomic_fetch_and(p, 15u32, $::memory::seq_cst);
    $::atomic_fetch_or(p, 16u32, $::memory::relaxed);
    $::atomic_fetch_xor(p, v, $::memory::acquire);
}
