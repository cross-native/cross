// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct mixed { f64 x; i32 y; };
struct pair { f64 a; f64 b; };
struct large { i64 a; i64 b; i64 c; };
union word { i32 i; f32 f; };
enum small [[underlying(u8)]] { nine = 9 };

[[variadic(void *ap "va_list")]]
global i32 total(in i32 n, ...) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += $::variadic_next(ap, i32);
    return sum;
}

global i32 read_list(in void *ap) {
    if ($::variadic_next(ap, enum small) != 9) return 1;
    void *other = $::variadic_copy(ap);
    struct mixed m = $::variadic_next(ap, struct mixed);
    if (m.x != 1.25 || m.y != 123) return 2;
    if ($::variadic_next(ap, i64) != 12345678901i64) return 3;
    if ($::variadic_next(ap, f64) != 2.5) return 4;
    struct pair p = $::variadic_next(ap, struct pair);
    if (p.a != 3.5 || p.b != 4.5) return 5;
    if (*$::variadic_next(ap, i32 *) != 77) return 6;
    union word w = $::variadic_next(ap, union word);
    if (w.i != 42) return 7;
    for (i32 i = 1; i <= 12; ++i) {
        if ($::variadic_next(ap, i32) != i) return 8;
        if ($::variadic_next(ap, f64) != (f64)i) return 9;
    }
    struct large big = $::variadic_next(ap, struct large);
    if (big.a != 99 || big.b != -1 || big.c != 1) return 10;
    if ($::variadic_next(ap, i32) != -7) return 11;
    struct mixed again = $::variadic_next(other, struct mixed);
    if (again.x != m.x || again.y != m.y) return 12;
    if ($::variadic_next(other, i64) != 12345678901i64) return 13;
    return 0;
}

[[variadic(void *ap "va_list")]]
global i32 read_arguments(in i32 fixed, ...) {
    if (fixed != 13 || $::variadic_next(ap, i32) != 9) return 14;
    $::variadic_start(ap);
    return read_list(ap);
}

#ifdef INTEROP
global i32 c_list(in void *args);
global i32 c_arguments(in i32 fixed, ...);

[[variadic(void *ap "va_list")]]
global i32 forward(in i32 fixed, ...) {
    return c_list(ap);
}

#define ARGS 13, nine, m, 12345678901i64, 2.5f32, p, &v, w, \
    1, 1.0, 2, 2.0, 3, 3.0, 4, 4.0, 5, 5.0, 6, 6.0, \
    7, 7.0, 8, 8.0, 9, 9.0, 10, 10.0, 11, 11.0, 12, 12.0, big, -7i16

#ifdef WIDE
union quad { f128 real; u128 bits; };
global i32 c_wide(in i32 fixed, ...);
[[variadic(void *ap "va_list")]]
global i32 read_wide(in i32 fixed, ...) {
    if ($::variadic_next(ap, i128) != -123) return 1;
    union quad q = {$::variadic_next(ap, f128)};
    if (q.bits != ((u128)0x3fff << 112)) return 2;
    for (i32 i = 1; i <= 9; ++i) {
        if ($::variadic_next(ap, f64) != (f64)i) return 3;
        if ($::variadic_next(ap, i32) != i) return 4;
    }
#ifdef EXTENDED
    if ($::variadic_next(ap, f80) != 1.25f80) return 5;
#endif
    if ($::variadic_next(ap, i128) != -456) return 6;
    union quad r = {$::variadic_next(ap, f128)};
    if (r.bits != ((u128)0x4000 << 112)) return 7;
    return 0;
}
#endif

#ifdef MS
global i32 c_integer(in i32 fixed, ...);
[[variadic(void *ap "va_list")]]
global i32 read_integer(in i32 fixed, ...) {
    if ($::variadic_next(ap, i128) != -123) return 1;
    if ($::variadic_next(ap, i32) != 456) return 2;
    return 0;
}
#endif

global i32 cross_caller() {
#ifdef MS
    i32 integer = c_integer(0, (i128)-123, 456);
    if (integer) return 80 + integer;
#endif
#ifdef WIDE
    i32 wide = c_wide(0, (i128)-123, 1.0f128,
        1.0, 1, 2.0, 2, 3.0, 3, 4.0, 4, 5.0, 5, 6.0, 6, 7.0, 7, 8.0, 8, 9.0, 9,
#ifdef EXTENDED
        1.25f80,
#endif
        (i128)-456, 2.0f128);
    if (wide) return 80 + wide;
#endif
    struct mixed m = {1.25, 123};
    struct pair p = {3.5, 4.5};
    struct large big = {99, -1, 1};
    union word w = {42};
    i32 v = 77;
    i32 result = c_arguments(ARGS);
    if (result != 0) return 60 + result;
    return forward(ARGS);
}
#else
struct single { f32 x; };
struct twins { f32 x; f32 y; };

[[variadic(void *ap "va_list")]]
static i32 read_singles(i32 n, ...) {
    for (i32 i = 0; i < n; ++i) {
        struct twins t = $::variadic_next(ap, struct twins);
        if (t.x != 3.0f32 || t.y != -1.5f32) return 8;
    }
    struct single last = $::variadic_next(ap, struct single);
    return last.x == 7.0f32 ? 0 : 9;
}

[[variadic(void *ap "va_list")]]
static i32 read_records(i32 fixed, ...) {
    struct mixed value = $::variadic_next(ap, struct mixed);
    if (value.x != 1.2500000001 || value.y != fixed) return 7;
    return 0;
}

[[variadic(void *ap "va_list")]]
static i32 walk(in i32 fixed, ...) {
    void *saved = $::variadic_copy(ap);
    if ($::variadic_next(ap, i32) != fixed) return 1;
    if ($::variadic_next(ap, f64) != 3.25) return 2;
    if ($::variadic_next(saved, i32) != fixed) return 3;
    if ($::variadic_next(saved, f64) != 3.25) return 4;
    for (i32 i = 1; i <= 30; ++i)
        if ($::variadic_next(ap, i32) != i) return 5;
    return 0;
}

global i32 test_main() {
    // Even the widest argument bank must cross over to the stack.
#define SEQUENCE 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, \
                 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30
    if (total(30, SEQUENCE) != 465) return 6;
    struct mixed value = {1.2500000001, 17};
    i32 status = read_records(17, value);
    if (status) return status;
    // On PowerPC the seventh pair straddles f13 and the stack.
    struct twins t = {3.0f32, -1.5f32};
    struct single last = {7.0f32};
    status = read_singles(7, t, t, t, t, t, t, t, last);
    if (status) return status;
    status = read_singles(0, last);
    if (status) return status;
    return walk(9, nine, 3.25, SEQUENCE);
}
#endif
