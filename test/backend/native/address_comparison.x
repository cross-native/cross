// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Addresses compare alike during translation and at run time. Each static
// object below holds a comparison that translation evaluates; the entry
// computes the same comparison at run time, through calls that are neither
// evaluated during translation nor inlined, and directly, where the
// optimizer may fold it.

struct pair { i32 arr[2]; i32 b; };
struct named { const u8 *name; i32 id; };

static const i32 t[2] = { 1, 2 };
static const i32 u[2] = { 3, 4 };
static const i32 *const p = &t[0];
static const struct pair s = { { 1, 2 }, 3 };
static i32 g(in i32 x) { return x; }
static i32 h(in i32 x) { return -x; }
static i32 (*const fp)(in i32 x) = g;
static const u8 *const text = "abc";
static const struct named hero = { "hero", 1 };
static const struct named heavy = { hero, .id = 2 };

[[noinline]] static i32 scan(in i32 n) {
first:
    if (n == 0) return 0;
second:
    return 1;
}

static bool local_differs() {
    i32 local[2] = { 0, 0 };
    return &local[0] != &t[0] && &local[1] - &local[0] == 1;
}

static const bool same_object = p == &t[0] && &t[1] != p && p + 1 == &t[1];
static const bool ordered = &t[0] < &t[1] && &t[2] >= &t[1] && &s.arr[1] < &s.b;
static const iptr span = &t[2] - &t[0];
static const iptr member_span = &s.arr[0] - &s.arr[2];
static const bool distinct = &t[0] != &u[0] && p != &u[1];
static const bool functions = fp == g && fp != h && g != h;
static const bool one_label = scan::first == scan::first;
static const bool not_null = p != 0 && fp != 0 && text != 0;
static const bool strings = text + 1 == &text[1] && text < text + 3 && heavy.name == hero.name;
static const iptr text_span = (text + 3) - text;
static const bool storage = local_differs();
static const bool absolute = (const i32 *)0x1000 < (const i32 *)0x2000;

[[noinline]] static bool equal(in const i32 *a, in const i32 *b) { return a == b; }
[[noinline]] static bool less(in const i32 *a, in const i32 *b) { return a < b; }
[[noinline]] static iptr distance(in const i32 *a, in const i32 *b) { return a - b; }
[[noinline]] static bool same_function(in i32 (*a)(in i32 x), in i32 (*b)(in i32 x)) { return a == b; }
[[noinline]] static bool same_label(in label a, in label b) { return a == b; }
[[noinline]] static bool same_byte(in const u8 *a, in const u8 *b) { return a == b; }
[[noinline]] static bool byte_less(in const u8 *a, in const u8 *b) { return a < b; }
[[noinline]] static iptr byte_distance(in const u8 *a, in const u8 *b) { return a - b; }

global i32 address_comparison_entry() {
    if (!same_object || !ordered || span != 2 || member_span != -2 || !distinct || !functions ||
        !one_label || !not_null || !strings || text_span != 3 || !storage || !absolute) return 2;
    if (same_object != $::runtime(equal(p, &t[0]) && !equal(&t[1], p) && equal(p + 1, &t[1]))) return 3;
    if (ordered != $::runtime(less(&t[0], &t[1]) && !less(&t[2], &t[1]) && less(&s.arr[1], &s.b))) return 4;
    if (span != $::runtime(distance(&t[2], &t[0])) ||
        member_span != $::runtime(distance(&s.arr[0], &s.arr[2]))) return 5;
    if (distinct != $::runtime(!equal(&t[0], &u[0]) && !equal(p, &u[1]))) return 6;
    if (functions != $::runtime(same_function(fp, g) && !same_function(fp, h) && !same_function(g, h))) return 7;
    if (one_label != $::runtime(same_label(scan::first, scan::first)) || scan(0) != 0) return 8;
    if (not_null != $::runtime(!equal(p, 0) && !same_function(fp, 0) && !same_byte(text, 0))) return 9;
    if (strings != $::runtime(same_byte(text + 1, &text[1]) && byte_less(text, text + 3) &&
                              same_byte(heavy.name, hero.name))) return 10;
    if (text_span != $::runtime(byte_distance(text + 3, text))) return 11;
    if (storage != $::runtime(local_differs())) return 12;
    if (absolute != $::runtime(less((const i32 *)0x1000, (const i32 *)0x2000))) return 13;
    if (same_object != $::runtime(p == &t[0] && &t[1] != p && p + 1 == &t[1]) ||
        ordered != $::runtime(&t[0] < &t[1] && &t[2] >= &t[1] && &s.arr[1] < &s.b) ||
        span != $::runtime(&t[2] - &t[0]) || member_span != $::runtime(&s.arr[0] - &s.arr[2]) ||
        distinct != $::runtime(&t[0] != &u[0] && p != &u[1]) ||
        functions != $::runtime(fp == g && fp != h && g != h) ||
        one_label != $::runtime(scan::first == scan::first) ||
        not_null != $::runtime(p != 0 && fp != 0 && text != 0) ||
        strings != $::runtime(text + 1 == &text[1] && text < text + 3 && heavy.name == hero.name) ||
        text_span != $::runtime((text + 3) - text)) return 14;
    return 1;
}
