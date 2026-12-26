// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include <cassert>
#include <cstdint>

struct Fields {
    uint64_t count;
    uint8_t tag, mask;
    uint16_t code;
    uint32_t value;
    int32_t step;
};
struct Row { uint32_t tag, words[11]; };
extern "C" {
int feed(int64_t x, int n) { return static_cast<int>(x >> 32) + n; }
int two_calls(int64_t);
int one_call();
uint64_t negative_word();
int keep_local(int);
uint32_t descending(Row*, uint32_t, uint32_t);
void add_word(int16_t*, int16_t);
int16_t sum_word(int16_t*, int16_t);
int old_word(int16_t*, int16_t);
uint64_t low_mask(uint64_t);
bool high_bit(uint64_t);
int signed_below(int8_t*);
int above_byte(int8_t*);
int above_word(int16_t*);
void add_three(int16_t*);
int stack_test(int);
int stack_cmp(int);
extern uint32_t storage;
extern uint32_t numbers[128];
uint32_t lookup(uint32_t, uint32_t);
uint32_t* address();
int minus_one();
int observe(int* p) { return *p; }
int local_address(int);
uint8_t* advance_pointer(uint8_t*, uintptr_t, int);
void stamp(Fields*);
void increase(Fields*);
void decrease(Fields*);
void advance(Fields*);
void retreat(Fields*);
void keep(Fields*);
void enable(Fields*);
void toggle(Fields*);
void invert(Fields*);
void negate(Fields*);
void shift(Fields*);
void down(Fields*);
void signed_down(Fields*);
void accumulate(Fields*, uint64_t);
int match(Fields*);
int equal_byte(Fields*);
int match_long(Fields*);
int has_bit(Fields*);
int has_word_bit(Fields*);
int below(Fields*, uint32_t);
uint8_t* offset(uint8_t*, uintptr_t);
int normalize(int, int);
int choose(int, int);
uint64_t retained(Fields*);
void alias(Fields*, uint64_t*);
int prior(Fields*, uint8_t*);
void device(Fields*);
void observed(Fields*, volatile uint64_t*);
uint32_t fetch();
int arms(Fields*, int);
int guarded_arms(Fields*, int);
int bounded(int, int, int);
int guarded(int, int, int*);
int test_path(int, int*);
int flag_users(uint64_t);
int live_condition(int, int, int*);
void alias_inc(Fields*, Fields*);
void alias_dec(Fields*, Fields*);
void alias_add(Fields*, Fields*);
void alias_and(Fields*, Fields*);
void alias_or(Fields*, Fields*);
void alias_xor(Fields*, Fields*);
void alias_neg(Fields*, Fields*);
void alias_not(Fields*, Fields*);
void alias_left(Fields*, Fields*);
void alias_right(Fields*, Fields*);
void alias_signed(Fields*, Fields*);
int alias_compare(Fields*, Fields*);
void volatile_output(Fields*);
void wide_left(Fields*);
void wide_right(Fields*);
void wide_literal(Fields*);
}

int main() {
    assert(two_calls(INT64_C(0x1700000001)) == 174);
    assert(one_call() == 129);
    assert(negative_word() == UINT32_MAX - 1);
    assert(keep_local(11) == 93 && keep_local(23) == 54);
    Row rows[4] = {};
    for (unsigned i = 0; i < 4; ++i) rows[i].tag = 11 * i;
    for (unsigned n = 0; n < 16; ++n) {
        unsigned expected = 17;
        for (unsigned i = n % 4; i; --i) expected += n * (expected + rows[i].tag);
        assert(descending(rows, n, 17) == expected);
    }
    int16_t total = -241;
    add_word(&total, 314);
    assert(total == 73);
    assert(sum_word(&total, -415) == -342 && total == -342);
    assert(old_word(&total, 311) == -342 && total == -31);
    assert(low_mask(~0ULL) == 0xfffffffcULL);
    assert(low_mask(0x7fffffff1234567bULL) == 0x12345678ULL);
    assert(!high_bit(0xffffffff7fffffffULL) && high_bit(0x80000000ULL));
    for (int n = -128; n < 128; ++n) {
        auto byte = int8_t(n);
        auto word = int16_t(n * 250);
        assert(signed_below(&byte) == (n < -37));
        assert(above_byte(&byte));
        assert(above_word(&word) == (word > 700));
        add_three(&word);
        assert(word == n * 250 + 3);
    }
    for (int n = -64; n <= 64; ++n) {
        assert(stack_test(n) == (n ? 45 : -2));
        assert(stack_cmp(n) == (n == 31));
    }
    assert(address() == &storage && minus_one() == -1);
    numbers[9] = 8;
    assert(lookup(9, 11) == (42 ^ 8) + 42);
    assert(lookup(9, 9) == 0);
    assert(fetch() == 0 && fetch() == 3);
    for (unsigned i = 0; i < 65536; ++i) {
        const auto start = (uint64_t(i) << 48) + i;
        Fields p{start, uint8_t(i), uint8_t(i), uint16_t(i), i, -int(i) * 8};
        assert(match(&p) == (i == 53) && equal_byte(&p) == (uint8_t(i) == 7));
        assert(match_long(&p) == (i == 515) && below(&p, 512) == (i < 512));
        assert(has_bit(&p) == !!(i & 96) && has_word_bit(&p) == !!(i & 1536));
        assert(normalize(i, 123) == (i <= 123) && choose(i, 123) == (i <= 123 ? int(i) + 7 : 122));
        increase(&p);
        assert(p.count == start + 1);
        decrease(&p);
        advance(&p);
        retreat(&p);
        assert(p.count == start - 5);
        accumulate(&p, 5);
        shift(&p);
        down(&p);
        signed_down(&p);
        assert(p.count == ((start << 3) >> 2) && p.step == -int(i));
        stamp(&p);
        enable(&p);
        toggle(&p);
        negate(&p);
        keep(&p);
        invert(&p);
        assert(p.tag == 35 && p.mask == (uint8_t(i) ^ 4) && p.code == uint16_t(-i));
        assert(p.value == ~(i & 63u));
        assert(prior(&p, &p.mask) == !!(i & 32) && p.mask == 0);
        p.count = start;
        assert(retained(&p) == start && p.count == start - 16);
        alias(&p, &p.count);
        assert(p.count == start - 32);
        device(&p);
        observed(&p, &p.count);
        assert(p.count == start - 26);
        assert(guarded_arms(&p, i % 2) == 102 && p.tag == i % 2 + 1 && p.count == 73);
        assert(guarded_arms(&p, -1) == -1 && p.count == 73);
        assert(arms(&p, i % 3) == 51 && p.tag == i % 3 + 1 && p.value == 27 && p.count == 72);
    }
    assert(flag_users(UINT64_MAX) == 2 && flag_users(0) == 1);
    assert(flag_users(32) == 1 && flag_users(1) == 0);
    for (int i = -16; i <= 16; ++i) {
        int stored = -99;
        assert(live_condition(i, 0, &stored) == (i < 0));
        assert(stored == (i < 0 ? i : -99));
        stored = -99;
        assert(bounded(i, 3, 21) == (i >= 7));
        assert(guarded(i, 9, &stored) == (i >= 0 && i <= 9 ? 1 : -1));
        assert(stored == (i < 0 ? -99 : i));
        const bool skip = i >= 0 && (i & 3);
        assert(test_path(i, &stored) == (skip ? 7 : 4));
        assert(stored == (i < 0 ? 4 : skip ? 2 : 5));
    }
    Fields p{7, 6, 12, 53, 127, -80};
    alias_inc(&p, &p);
    assert(p.count == 8);
    alias_dec(&p, &p);
    assert(p.count == 7);
    alias_add(&p, &p);
    assert(p.count == 18);
    alias_and(&p, &p);
    alias_or(&p, &p);
    alias_xor(&p, &p);
    assert(p.value == 63 && p.tag == 38 && p.mask == 8);
    assert(alias_compare(&p, &p) && p.code == 45);
    p.code = 31;
    alias_neg(&p, &p);
    alias_not(&p, &p);
    assert(p.code == uint16_t(-31) && p.value == ~63u);
    alias_left(&p, &p);
    assert(p.count == 144);
    alias_right(&p, &p);
    alias_signed(&p, &p);
    assert(p.count == 36 && p.step == -10);
    volatile_output(&p);
    assert(p.count == 47);
    wide_left(&p);
    wide_right(&p);
    assert(p.tag == 0 && p.code == 0);
    wide_literal(&p);
    assert(p.count == 0x100000003ULL);
    uint8_t bytes[7]{};
    assert(local_address(54) == 54);
    assert(offset(bytes, 5) == bytes + 5);
    assert(advance_pointer(bytes, 2, 3) == bytes + 6);
    assert(advance_pointer(bytes, 2, 0) == bytes);
}
