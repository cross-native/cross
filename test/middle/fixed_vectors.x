// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u8 bytes [[vector_size(32)]];
typedef i32 three [[ext_vector_type(3)]];
typedef i16 shorts [[ext_vector_type(3)]];
typedef f32 floats [[ext_vector_type(3)]];
typedef u32 words [[vector_size(128)]];
typedef u64 single [[vector_size(8)]];
typedef u16 pair [[vector_size(4), aligned(1)]];

typedef i64 quads [[vector_size(16)]];

[[noinline]] static i64 shift(i64 n, u32 i) {
    quads x = n;
    x[1] = n + 4;
    x = x >> 1;
    return x[i];
}

static bytes a, b, d;
static volatile words memory;
static volatile pair small;

[[noinline]] static void combine(bytes *dst, const bytes *x, const bytes *y) {
    *dst = *x ^ *y;
}

[[noinline]] static i32 compute(u32 n, u32 k) {
    three x = 7;
    x[k] = -11;
    for (u32 i = 0; i < n; ++i) x = x * 2 + 1;
    three mask = x < 0;
    shorts h = (shorts)(x / 3);
    floats f = h;
    three y = f + 1.0f32;
    if (mask[k] != -1 || mask[0] != 0 || x[k] != -81) return 1;
    if (y[k] != -26 || y[0] != 22 || y[1] != 22) return 2;

    single s = 0x8000000000000001u64;
    s = s >> 63;
    if (s[0] != 1) return 3;
    words w = 11;
    w[16] = 37;
    w[k + 29] = 19;
    memory = w;
    words t = memory;
    if (t[0] != 11 || t[16] != 37 || t[31] != 19) return 4;
    pair p = 0x1234;
    p[1] = 0x5678;
    small = p;
    p = small;
    if (p[0] != 0x1234 || p[1] != 0x5678) return 5;
    return 0;
}

global i32 test_entry() {
    a = 0xa5;
    b = 0x5a;
    b[13] = 0;
    combine(&d, &a, &b);
    for (u32 i = 0; i < 32; ++i)
        if (d[i] != (i == 13 ? 0xa5 : 0xff)) return 6;
    if (shift(-8, 1) != -2) return 7;
    return compute(3, 2);
}

global i32 test_main() { return test_entry(); }
