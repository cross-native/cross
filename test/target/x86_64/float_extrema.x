// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define EXTREMA(T) \
struct Set_##T { i64 tag; T item[36]; }; \
global T read_low_##T(in struct Set_##T *a, in struct Set_##T *b, in i32 i) { \
    return a->item[i] < b->item[i] ? a->item[i] : b->item[i]; \
} \
global T read_high_##T(in struct Set_##T *a, in struct Set_##T *b, in i32 i) { \
    if (a->item[i] > b->item[i]) return a->item[i]; \
    return b->item[i]; \
} \
global T lesser_##T(in T x, in T y) { return x < y ? x : y; } \
global T greater_##T(in T x, in T y) { return x > y ? x : y; } \
global T reversed_##T(in T x, in T y) { return x < y ? y : x; } \
global T tied_##T(in T x, in T y) { return x >= y ? x : y; } \
global void low_##T(in T *dst, in const T *src, in uptr n) { \
    for (uptr i = 0; i < n; ++i) { \
        const T x = dst[i]; \
        const T y = src[i]; \
        dst[i] = x < y ? x : y; \
    } \
} \
global void high_##T(in T *dst, in const T *src, in uptr n) { \
    for (uptr i = 0; i < n; ++i) { \
        const T x = dst[i]; \
        const T y = src[i]; \
        dst[i] = x < y ? y : x; \
    } \
}

EXTREMA(f32)
EXTREMA(f64)

global f32 magnitude(f32 x, f32 y) {
    return (f32)$::fabs((f64)(x + y));
}

global f32 raw_magnitude(f32 x) {
    return (f32)$::fabs((f64)x);
}
