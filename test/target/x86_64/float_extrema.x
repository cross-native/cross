// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define EXTREMA(T) \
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
