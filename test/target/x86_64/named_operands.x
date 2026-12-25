// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Loads, constants and addresses that one instruction reads become its operand.

typedef void (*Action)(void);
struct Item { f32 x, y, z; i16 turn; u8 red; i8 step; i32 count; struct Item *next; Action act; };

static struct Item items[8];
static i32 words[64];
static f32 weights[16];
static f64 wide[4];
static i64 longs[4];
static u16 flags;
static u8 small;
static i32 counter;
static i32 *where;
static volatile f32 port;
static i32 calls;

[[noinline]] global void hit(void) { ++calls; }

[[noinline]] global f32 gain(in f32 a) { return a * weights[3] - 0.75f32; }

// The store may write what the first statement read.
[[noinline]] global f32 kept(in f32 *p, in f32 a) {
    f32 old = weights[2];
    *p = a;
    return a * old;
}

[[noinline]] global i32 kept_sum(in i32 *p, in i32 a) {
    i32 old = words[9];
    *p = a;
    return a + old;
}

[[noinline]] global i32 cell(in i32 i) { return words[i - 1] - words[2]; }

[[noinline]] global i32 guarded(in i32 i) {
    if (words[7] > i) return 1;
    return words[i] - words[2];
}

[[noinline]] global void mark(in i32 i) {
    items[i].y = 0.0f32;
    items[i].count += 3;
    items[2].z = -1.5f32;
}

[[noinline]] global void link(in i32 kind) {
    if (kind) items[1].next = &items[3];
    else where = &words[5];
    items[1].act = hit;
}

[[noinline]] global i32 starts(in const i32 *p) { return p == words ? 3 : 8; }

[[noinline]] global i32 same(in f32 a, in f32 b) {
    if (a == b) { hit(); return 1; }
    return 0;
}

[[noinline]] global i32 differs(in const f64 *a, in f64 b) {
    if (*a != b) { hit(); return 1; }
    return 0;
}

[[noinline]] global i32 find(in const f32 *p, in f32 key) {
    i32 n = 0;
    while (p[n] != key) ++n;
    return n;
}

[[noinline]] global f32 minus(in f32 a) { return -a; }
[[noinline]] global f64 minus_wide(in f64 a) { return -a; }
[[noinline]] global f32 size_of(in f32 a) { return $::fabs(a); }
[[noinline]] global f64 size_of_wide(in f64 a) { return $::fabs(a); }
[[noinline]] global f32 sign_of(in f32 a, in f32 b) { return $::copysign(a, b); }
[[noinline]] global f64 sign_of_wide(in f64 a, in f64 b) { return $::copysign(a, b); }

[[noinline]] global f32 turned(in i32 i) {
    return (f32)items[i].turn * 0.5f32 + (f32)items[i].red + (f32)items[i].step + (f32)items[i].count;
}

[[noinline]] global i32 updates(in i32 a) {
    counter += a;
    flags |= 0x8010u16;
    small -= 1u8;
    longs[1] ^= 0xffi64;
    return --words[11] == 0 ? 5 : words[11];
}

[[noinline]] global void constants(in f32 *p, in f64 *q) {
    p[0] = 1.0f32;
    p[1] = -0.0f32;
    p[2] = 0.0f32;
    q[0] = 1.5;
    q[1] = 0.0;
    wide[2] = 0.0;
}

[[noinline]] global f32 twice(void) { return port + port; }

[[noinline]] global f32 across(in f32 a, in f32 b, in i32 k) {
    hit();
    return a * b + (f32)k;
}

union Single { f32 value; u32 bits; };
union Double { f64 value; u64 bits; };
static u32 single_bits(in f32 a) { union Single s; s.value = a; return s.bits; }
static u64 double_bits(in f64 a) { union Double d; d.value = a; return d.bits; }

global i32 test_entry() {
    union Single quiet; quiet.bits = 0x7fc00000u32;
    union Double wide_quiet; wide_quiet.bits = 0x7ff8000000000000u64;
    f32 nan = quiet.value;
    f64 wide_nan = wide_quiet.value;
    for (i32 i = 0; i < 64; ++i) words[i] = i * i;
    for (i32 i = 0; i < 16; ++i) weights[i] = (f32)i * 0.5f32;
    if (gain(2.0f32) != 2.25f32) return 1;
    if (kept(&weights[2], 5.0f32) != 5.0f32 || weights[2] != 5.0f32) return 2;
    if (kept_sum(&words[9], 7) != 88 || words[9] != 7) return 3;
    if (cell(1) != -4 || cell(64) != 3965 || guarded(5) != 1 || guarded(60) != 3596) return 4;
    items[2].count = 4; items[2].y = 9.0f32;
    mark(2);
    if (items[2].count != 7 || items[2].y != 0.0f32 || items[2].z != -1.5f32) return 5;
    link(1); link(0);
    if (items[1].next != &items[3] || where != &words[5] || where[0] != 25) return 6;
    calls = 0; items[1].act();
    if (calls != 1 || starts(words) != 3 || starts(words + 1) != 8) return 7;
    if (same(1.0f32, 1.0f32) != 1 || same(1.0f32, 2.0f32) || same(nan, 1.0f32) || same(nan, nan) ||
        same(-0.0f32, 0.0f32) != 1) return 8;
    f64 one = 1.0;
    if (differs(&one, 1.0) || differs(&one, 2.0) != 1 || differs(&one, wide_nan) != 1 ||
        differs(&wide_nan, wide_nan) != 1) return 9;
    if (find(weights, 5.0f32) != 2 || find(weights + 3, 3.0f32) != 3) return 10;
    if (single_bits(minus(0.0f32)) != 0x80000000u32 || minus(-2.5f32) != 2.5f32 ||
        double_bits(minus_wide(0.0)) != 0x8000000000000000u64 || minus_wide(3.5) != -3.5) return 11;
    if (size_of(-2.0f32) != 2.0f32 || single_bits(size_of(-0.0f32)) != 0u32 || size_of_wide(-7.0) != 7.0 ||
        size_of_wide(7.0) != 7.0) return 12;
    if (sign_of(3.0f32, -0.0f32) != -3.0f32 || sign_of(-3.0f32, 1.0f32) != 3.0f32 ||
        sign_of_wide(3.0, -1.0) != -3.0 || sign_of_wide(-3.0, 0.0) != 3.0) return 13;
    items[4].turn = -300i16; items[4].red = 200u8; items[4].step = -100i8; items[4].count = 70000;
    if (turned(4) != 69950.0f32) return 14;
    counter = 10; flags = 1u16; small = 0u8; longs[1] = -1i64; words[11] = 2;
    if (updates(-3) != 1 || updates(1) != 5 || counter != 8 || flags != 0x8011u16 || small != 254u8 ||
        longs[1] != -1i64) return 15;
    f32 narrow[3] = {7.0f32, 7.0f32, 7.0f32};
    wide[0] = wide[1] = wide[2] = 7.0;
    constants(narrow, wide);
    if (narrow[0] != 1.0f32 || single_bits(narrow[1]) != 0x80000000u32 || single_bits(narrow[2]) != 0u32 ||
        wide[0] != 1.5 || wide[1] != 0.0 || wide[2] != 0.0) return 16;
    port = 1.25f32;
    if (twice() != 2.5f32 || across(3.0f32, 4.0f32, 5) != 17.0f32) return 17;
    return 0;
}
