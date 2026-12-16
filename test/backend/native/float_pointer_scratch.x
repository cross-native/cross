// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TEST_ABI
#define TEST_ABI "x"
#endif

// Keep the pointers live through other volatile transfers. The larger
// rotation needs more addresses and data values than either bank holds.
#define ROTATE(T) \
[[abi(TEST_ABI), noinline]] global void rotate_##T( \
    volatile T *a, volatile T *b, volatile T *c, volatile T *d, \
    volatile T *e, volatile T *f, volatile T *g, volatile T *h, \
    volatile T *i, volatile T *j, volatile T *k, volatile T *l, \
    volatile T *m, volatile T *n, volatile T *o, volatile T *p, \
    volatile T *q, volatile T *r) { \
    T a0 = *a, b0 = *b, c0 = *c, d0 = *d, e0 = *e, f0 = *f; \
    T g0 = *g, h0 = *h, i0 = *i, j0 = *j, k0 = *k, l0 = *l; \
    T m0 = *m, n0 = *n, o0 = *o, p0 = *p, q0 = *q, r0 = *r; \
    *a = b0; *b = c0; *c = d0; *d = e0; *e = f0; *f = g0; \
    *g = h0; *h = i0; *i = j0; *j = k0; *k = l0; *l = m0; \
    *m = n0; *n = o0; *o = p0; *p = q0; *q = r0; *r = a0; \
} \
[[noinline]] static void swap_##T(T *a, T *b, T *c, T *d, T *e, T *f, T *g, T *h) { \
    T x = *a, y = *b, z = *c, w = *d; \
    *a = *e; *b = *f; *c = *g; *d = *h; \
    *e = x; *f = y; *g = z; *h = w; \
} \
[[abi(TEST_ABI), noinline]] global bool check_##T() { \
    T data[18]; \
    for (uptr i = 0; i < 18; ++i) data[i] = (T)(i + 1); \
    rotate_##T(data, data+1, data+2, data+3, data+4, data+5, \
               data+6, data+7, data+8, data+9, data+10, data+11, \
               data+12, data+13, data+14, data+15, data+16, data+17); \
    swap_##T(data, data+1, data+2, data+3, data+4, data+5, data+6, data+7); \
    for (uptr i = 0; i < 17; ++i) { \
        uptr lane = i < 8 ? (i ^ 4) : i; \
        if (data[i] != (T)(lane + 2)) return 0; \
    } \
    return data[17] == (T)1; \
}

ROTATE(f32)
ROTATE(f64)
ROTATE(f80)
ROTATE(f128)

global i32 test_entry() {
    if (!check_f32()) return 1;
    if (!check_f64()) return 2;
    if (!check_f80()) return 3;
    if (!check_f128()) return 4;
    return 0;
}
