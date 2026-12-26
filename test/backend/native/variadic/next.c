// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifdef MS
#define ABI __attribute__((ms_abi))
#define LIST __builtin_ms_va_list
#define START __builtin_ms_va_start
#define END __builtin_ms_va_end
#else
#define ABI
#define LIST __builtin_va_list
#define START __builtin_va_start
#define END __builtin_va_end
#endif
#define NEXT(t) __builtin_va_arg(ap, t)

struct mixed { double x; int y; };
struct pair { double a, b; };
struct large { long long a, b, c; };
union word { int i; float f; };

ABI int read_list(LIST);
ABI int read_arguments(int, ...);
ABI int total(int, ...);
ABI int cross_caller(void);

ABI int c_list(LIST ap) {
    if (NEXT(int) != 9) return 1;
    struct mixed m = NEXT(struct mixed);
    if (m.x != 1.25 || m.y != 123) return 2;
    if (NEXT(long long) != 12345678901LL) return 3;
    if (NEXT(double) != 2.5) return 4;
    struct pair p = NEXT(struct pair);
    if (p.a != 3.5 || p.b != 4.5) return 5;
    if (*NEXT(int *) != 77) return 6;
    if (NEXT(union word).i != 42) return 7;
    for (int i = 1; i <= 12; ++i) {
        if (NEXT(int) != i) return 8;
        if (NEXT(double) != i) return 9;
    }
    struct large big = NEXT(struct large);
    if (big.a != 99 || big.b != -1 || big.c != 1) return 10;
    if (NEXT(int) != -7) return 11;
    return 0;
}

ABI int c_arguments(int fixed, ...) {
    LIST ap;
    START(ap, fixed);
    int status = c_list(ap);
    END(ap);
    return status;
}

static ABI int forward_to_cross(int fixed, ...) {
    LIST ap;
    START(ap, fixed);
    int status = read_list(ap);
    END(ap);
    return status;
}

#define ARGS 13, (unsigned char)9, m, 12345678901LL, 2.5f, p, &v, w, \
    1, 1., 2, 2., 3, 3., 4, 4., 5, 5., 6, 6., \
    7, 7., 8, 8., 9, 9., 10, 10., 11, 11., 12, 12., big, -7

#ifdef WIDE
#ifdef EXTENDED
typedef __float128 quad;
#else
typedef long double quad;
#endif
typedef unsigned __int128 bits;
union image { quad real; bits value; };
int read_wide(int, ...);
int c_wide(int fixed, ...) {
    LIST ap;
    START(ap, fixed);
    if (NEXT(__int128) != -123) return 1;
    union image q = {NEXT(quad)};
    if (q.value != ((bits)0x3fff << 112)) return 2;
    for (int i = 1; i <= 9; ++i) {
        if (NEXT(double) != i) return 3;
        if (NEXT(int) != i) return 4;
    }
#ifdef EXTENDED
    if (NEXT(long double) != 1.25L) return 5;
#endif
    if (NEXT(__int128) != -456) return 6;
    union image r = {NEXT(quad)};
    END(ap);
    return r.value == ((bits)0x4000 << 112) ? 0 : 7;
}
#endif

#if defined(MS) || defined(_WIN64)
ABI int read_integer(int, ...);
ABI int c_integer(int fixed, ...) {
    LIST ap;
    START(ap, fixed);
    if (NEXT(__int128) != -123) return 1;
    if (NEXT(int) != 456) return 2;
    END(ap);
    return 0;
}
#endif

int test_main(void) {
#if defined(MS) || defined(_WIN64)
    int integer = read_integer(0, (__int128)-123, 456);
    if (integer) return 70 + integer;
#endif
#ifdef WIDE
    int wide = read_wide(0, (__int128)-123, (quad)1,
        1., 1, 2., 2, 3., 3, 4., 4, 5., 5, 6., 6, 7., 7, 8., 8, 9., 9,
#ifdef EXTENDED
        1.25L,
#endif
        (__int128)-456, (quad)2);
    if (wide) return 70 + wide;
#endif
    struct mixed m = {1.25, 123};
    struct pair p = {3.5, 4.5};
    struct large big = {99, -1, 1};
    union word w = {42};
    int v = 77;
    if (total(10, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10) != 55) return 99;
    int status = read_arguments(ARGS);
    if (status) return status;
    status = forward_to_cross(ARGS);
    if (status) return 20 + status;
    status = cross_caller();
    return status ? 40 + status : 0;
}
