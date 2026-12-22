// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define CONVERT(T) \
    [[noinline]] global void read_##T(in const T *p, in f32 *d, u32 n) { \
        for (u32 i = 0; i < n; ++i) d[i] = (f32)p[i]; \
    } \
    [[noinline]] global void write_##T(in const f32 *p, in T *d, u32 n) { \
        for (u32 i = 0; i < n; ++i) d[i] = (T)p[i]; \
    }

CONVERT(u8)
CONVERT(i8)
CONVERT(u16)
CONVERT(i16)

[[noinline]] global void scaled(in const i8 *p, in i8 *d, in f32 *x) {
    x[0] = (f32)p[0] * 0.25f32;
    d[0] = (i8)(x[1] * 4.0f32);
    d[1] = (i8)(i32)x[2];
}

#define CHECK(T, LO, HI) { \
    T src[] = {LO, HI, 1, 0, LO, HI, 2, 3, LO}; \
    T dst[10]; \
    f32 values[10]; \
    for (u32 n = 0; n <= 9; ++n) { \
        values[n] = -100000.0f32; \
        dst[n] = 17; \
        read_##T(src, values, n); \
        for (u32 j = 0; j < n; ++j) { \
            if (values[j] != (f32)src[j]) return 41; \
            values[j] += values[j] < 0 ? -0.5f32 : 0.5f32; \
        } \
        write_##T(values, dst, n); \
        if (dst[n] != 17 || values[n] != -100000.0f32) return 42; \
        for (u32 j = 0; j < n; ++j) if (dst[j] != src[j]) return 43; \
    } \
}

global i32 conversions() {
    CHECK(u8, 0, 255)
    CHECK(i8, -128, 127)
    CHECK(u16, 0, 65535)
    CHECK(i16, -32768, 32767)
    i8 src[] = {-33};
    i8 dst[2];
    f32 x[] = {0, -5.125f32, 259.5f32};
    scaled(src, dst, x);
    if (x[0] != -8.25f32 || dst[0] != -20 || dst[1] != 3) return 44;
    return 0;
}
