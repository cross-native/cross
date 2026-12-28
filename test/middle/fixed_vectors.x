// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u8 bytes [[vector_size(32)]];
typedef u8 tail [[ext_vector_type(17)]];
typedef i32 seven [[ext_vector_type(7)]];
typedef i32 three [[ext_vector_type(3)]];
typedef u8 octets [[ext_vector_type(12)]];
union image { three lanes; octets raw; };
union word { i32 value; u8 raw[4]; };
typedef i16 shorts [[ext_vector_type(3)]];
typedef f32 floats [[ext_vector_type(3)]];
typedef u32 words [[vector_size(128)]];
typedef u64 single [[vector_size(8)]];
typedef u16 pair [[vector_size(4), aligned(1)]];

typedef i64 quads [[vector_size(16)]];

global i32 dot(const three *a, const three *b, u32 i) {
    three product = *a * *b;
    return product[i] + product[1];
}

global i32 sum(const seven *a, const seven *b, u32 i) {
    seven partial = *a + *b;
    return partial[i] + partial[0];
}

[[noinline]] static void multiply(tail *dst, const tail *a, const tail *b) {
    *dst = *a * *b;
}

[[noinline]] static i64 shift(i64 n, u32 i) {
    quads x = n;
    x[1] = n + 4;
    x = x >> 1;
    return x[i];
}

[[abi("x"), noinline]] static three advance(three x, i32 y, three z) {
    x[0] = x[0] + y;
    return x + z;
}

[[abi("x"), noinline]] static words rotate(words w, u32 k) {
    w[k] = w[0] + 100;
    return w + 1;
}

[[abi("x"), noinline]] static single plus(single x, single y) {
    return x + y;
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

// Two selections read one comparison of promoted lanes.
typedef u8 bytes64 [[ext_vector_type(64)]];
[[noinline, runtime_only]]
global void ordered(bytes64 *to, const bytes64 *a, const bytes64 *b) {
    bytes64 x = *a, y = *b;
    bytes64 mask = x < y;
    bytes64 low = (mask & x) | (~mask & y);
    bytes64 high = (mask & y) | (~mask & x);
    *to = ((x + high) ^ low) + y;
}

global i32 test_entry() {
    a = 0xa5;
    b = 0x5a;
    b[13] = 0;
    combine(&d, &a, &b);
    for (u32 i = 0; i < 32; ++i)
        if (d[i] != (i == 13 ? 0xa5 : 0xff)) return 6;
    if (shift(-8, 1) != -2) return 7;
    three v = 3;
    v[2] = 1;
    three result = advance(v, 7, v);
    if (result[0] != 13 || result[1] != 6 || result[2] != 2) return 8;
    words w = 5;
    w = rotate(w, 31);
    if (w[0] != 6 || w[31] != 106) return 9;
    single value = 0x8000000000000001u64;
    value = plus(value, value);
    if (value[0] != 2) return 10;
    tail x = 17;
    tail y = 16;
    y[16] = 15;
    multiply(&x, &x, &y);
    if (x[0] != 16 || x[15] != 16 || x[16] != 255) return 11;
    union image view;
    union word expected;
    expected.value = 0x12345678;
    v[1] = expected.value;
    view.lanes = v;
    octets raw = view.raw;
    for (u32 j = 0; j < 4; j++)
        if (raw[4 + j] != expected.raw[j]) return 12;
    bytes64 first, second, both;
    for (u32 k = 0; k < 64; ++k) {
        first[k] = (u8)(k * 7);
        second[k] = (u8)(200 - k * 3);
    }
    ordered(&both, &first, &second);
    for (u32 k = 0; k < 64; ++k) {
        u8 l = (u8)(k * 7), r = (u8)(200 - k * 3);
        if (both[k] != (u8)(((l + (l < r ? r : l)) ^ (l < r ? l : r)) + r)) return 13;
    }
    return compute(3, 2);
}

global i32 test_main() { return test_entry(); }
