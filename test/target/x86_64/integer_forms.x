// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Fields {
    u64 count;
    u8 tag;
    u8 mask;
    u16 code;
    u32 value;
    i32 step;
} Fields;

global u32 storage;
global u32 [[atomic]] shared;
global u32 *address() { return &storage; }
global i32 minus_one() { return -1; }
global void stamp(Fields *p) { p->tag = 3; }
global void increase(Fields *p) { p->count += 1; }
global void decrease(Fields *p) { p->count -= 1; }
global void advance(Fields *p) { p->count += 11; }
global void retreat(Fields *p) { p->count -= 16; }
global void keep(Fields *p) { p->value &= 63; }
global void enable(Fields *p) { p->tag |= 32; }
global void toggle(Fields *p) { p->mask ^= 4; }
global void invert(Fields *p) { p->value = ~p->value; }
global void negate(Fields *p) { p->code = -p->code; }
global void shift(Fields *p) { p->count <<= 3; }
global void down(Fields *p) { p->count >>= 2; }
global void signed_down(Fields *p) { p->step >>= 3; }
global void accumulate(Fields *p, u64 x) { p->count += x; }
global i32 match(Fields *p) { return p->code == 53; }
global i32 equal_byte(Fields *p) { return p->tag == 7; }
global i32 match_long(Fields *p) { return p->value == 515; }
global i32 has_bit(Fields *p) { return (p->mask & 96) != 0; }
global i32 has_word_bit(Fields *p) { return (p->code & 1536) != 0; }
global i32 below(Fields *p, u32 x) { return p->value < x; }
global u8 *offset(u8 *p, uptr i) { return p + i; }
global i32 normalize(i32 a, i32 b) { return (a <= b) != 0; }
global i32 choose(i32 a, i32 b) { if ((a <= b) != 0) return a + 7; return b - 1; }

global u64 retained(Fields *p) {
    u64 before = p->count;
    p->count = before - 16;
    return before;
}
global void alias(Fields *p, u64 *q) {
    u64 before = p->count;
    *q = 19;
    p->count = before - 16;
}
global i32 prior(Fields *p, u8 *q) {
    u8 before = p->mask;
    *q = 0;
    return (before & 32) != 0;
}
global void device(volatile Fields *p) { p->count += 3; }
global void observed(Fields *p, volatile u64 *q) {
    u64 before = p->count;
    *q = 8;
    p->count = before + 3;
}
global u32 fetch() { return $::atomic_fetch_add(&shared, 3u32, $::memory::relaxed); }
global i32 arms(Fields *p, i32 mode) {
    if (mode < 1) {
        p->tag = 1;
        p->value = 27;
        p->count = 72;
        return 51;
    }
    if (mode < 2) {
        p->tag = 2;
        p->value = 27;
        p->count = 72;
        return 51;
    }
    p->tag = 3;
    p->value = 27;
    p->count = 72;
    return 51;
}

global i32 bounded(i32 x, i32 y, i32 z) {
    return x > 0 && y > 0 && z <= x * y;
}
global i32 guarded(i32 x, i32 limit, i32 *result) {
    bool valid;
    if (x < 0) valid = (bool)0;
    else {
        *result = x;
        valid = x <= limit;
    }
    if (valid) return 1;
    return -1;
}
global i32 test_path(i32 x, i32 *result) {
    i32 mask;
    if (x < 0) {
        *result = 1;
        mask = 0;
    } else {
        *result = 2;
        mask = x & 3;
    }
    if (mask) return 7;
    *result += 3;
    return 4;
}

global i32 observe(i32 *p);
global i32 local_address(i32 x) {
    i32 saved = x;
    return observe(&saved);
}

global u8 *advance_pointer(u8 *p, uptr n, i32 k) {
    while (k > 0) {
        p += n;
        k--;
    }
    return p;
}

// Two earlier tests can both try to hoist the last subtraction.
// OR writes flags between the two possible users.
global i32 flag_users(u64 x) {
    i32 result = x == 0xffffffffffffffffu64 || x - 1u64 >= 0xfffffffffffffffeu64;
    if (0xffffffffffffffffu64 == x || (x & 32u64) == 32u64) result = 0xffffffffffffffffu64 >= x;
    if (x - 0xffffffffffffffffu64 <= 0u64) result += 1;
    return result;
}

global i32 live_condition(i32 a, i32 b, i32 *p) {
    bool less = a < b;
    if (less) *p = a;
    return (i32)less;
}

// Each intervening store may overwrite exactly the bytes just read.
#define ALIAS_CASE(name, type, member, expression) \
    global void name(Fields *p, Fields *q) { \
        type x = p->member; \
        q->member = 45; \
        p->member = (expression); \
    }
ALIAS_CASE(alias_inc, u64, count, x + 1)
ALIAS_CASE(alias_dec, u64, count, x - 1)
ALIAS_CASE(alias_add, u64, count, x + 11)
ALIAS_CASE(alias_and, u32, value, x & 63)
ALIAS_CASE(alias_or, u8, tag, x | 32)
ALIAS_CASE(alias_xor, u8, mask, x ^ 4)
ALIAS_CASE(alias_neg, u16, code, -x)
ALIAS_CASE(alias_not, u32, value, ~x)
ALIAS_CASE(alias_left, u64, count, x << 3)
ALIAS_CASE(alias_right, u64, count, x >> 2)
ALIAS_CASE(alias_signed, i32, step, x >> 3)
#undef ALIAS_CASE

global i32 alias_compare(Fields *p, Fields *q) {
    u16 before = p->code;
    q->code = 45;
    return before == 53;
}
global void volatile_output(Fields *p) {
    ((volatile Fields *)p)->count = p->count + 11;
}
global void wide_left(Fields *p) { p->tag = (u8)((u64)p->tag << 32); }
global void wide_right(Fields *p) { p->code = (u16)((u64)p->code >> 33); }
global void wide_literal(Fields *p) { p->count = 0x100000003u64; }

global i32 guarded_arms(Fields *p, i32 mode) {
    if (mode < 0) return mode;
    if (mode == 0) {
        p->tag = 1;
        i32 n = 91;
        p->count = 73;
        return observe(&n) + 11;
    }
    p->tag = 2;
    i32 m = 91;
    p->count = 73;
    return observe(&m) + 11;
}

global i32 stack_test(i32 n) {
    observe(&n);
    return n ? 45 : -2;
}

global i32 stack_cmp(i32 n) {
    observe(&n);
    return n == 31;
}

// The descending loop's guard may compare a word with a promoted -1.
struct Row { u32 tag; u32 words[11]; };
global u32 descending(struct Row* p, u32 n, u32 base) {
    i16 limit = (i16)(n & 3u32);
    for (i16 i = (i16)(limit - 1); i >= 0; --i) {
        base += n * (base + p[i + 1].tag);
    }
    return base;
}

global i32 signed_below(in i8 *p) { return (i32)*p < -37; }
global i32 above_byte(in i8 *p) { return (i32)*p < 154; }
global i32 above_word(in i16 *p) { return (i32)*p > 700; }
global void add_three(in i16 *p) { *p += 3; }

global u64 low_mask(in u64 x) { return x & 4294967292u64; }
global bool high_bit(in u64 x) { return (x & 2147483648u64) != 0u64; }

global void add_word(in i16 *p, in i16 n) { *p += n; }
global i16 sum_word(in i16 *p, in i16 n) {
    *p += n;
    return *p;
}
global i32 old_word(in i16 *p, in i16 n) {
    i32 old = *p;
    *p += n;
    return old;
}

global i32 feed(i64 x, i32 n);
global i32 two_calls(i64 x) {
    return feed(x, 1) + feed(x, 127);
}
global i32 one_call(void) {
    return feed(42, 128) + 1;
}
global u64 negative_word(void) { return (u64)(u32)-2; }
global i32 keep_local(i32 n) {
    volatile i32 v = n;
    return v + (n > 20 ? 31 : 82);
}

global u32 numbers[128];
global u32 lookup(u32 p, u32 count) {
    u32 result = 0;
    for (u32 i = p; i != count; ++i) result += numbers[i] ^ 42u32;
    return result;
}
