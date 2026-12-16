// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef u32 words [[vector_size(16)]];
typedef u8 bytes [[vector_size(16)]];

// The logical select used without a word blend needs two temporaries.
[[noinline]] global void choose(in i16 *p, in uptr n, in i16 limit, in i16 replacement) {
    for (uptr i = 0; i < n; ++i) {
        const i16 x = p[i];
        p[i] = x < limit ? replacement : x;
    }
}

// A horizontal sum must leave the original lanes available on the taken edge.
[[noinline]] global u32 sum(in const words *src, in words *dst) {
    words v = *src;
    u32 total = v[0] + v[1] + v[2] + v[3];
    if (total != 0u32) *dst = v;
    return total;
}

// Keep fourteen vectors live through the two word products of a byte multiply.
[[noinline]] global void insert_product(in bytes *p, in uptr i) {
    bytes a = p[i], b = p[i + 1], c = p[i + 2], d = p[i + 3];
    bytes e = p[i + 4], f = p[i + 5], g = p[i + 6], h = p[i + 7];
    bytes j = p[i + 8], k = p[i + 9], l = p[i + 10], m = p[i + 11];
    bytes n = p[i + 12], o = p[i + 13];
    p[i] = a * b;
    p[i + 1] = a; p[i + 2] = b; p[i + 3] = c; p[i + 4] = d;
    p[i + 5] = e; p[i + 6] = f; p[i + 7] = g; p[i + 8] = h;
    p[i + 9] = j; p[i + 10] = k; p[i + 11] = l; p[i + 12] = m;
    p[i + 13] = n; p[i + 14] = o;
}

// A zero rebuilt as the right operand of a packed add needs XMM1.
typedef f32 floats [[vector_size(16)]];
[[noinline]] global void insert_sum(in floats *p, in uptr i) {
    floats a = p[i], b = p[i + 1], c = p[i + 2], d = p[i + 3];
    floats e = p[i + 4], f = p[i + 5], g = p[i + 6], h = p[i + 7];
    floats j = p[i + 8], k = p[i + 9], l = p[i + 10], m = p[i + 11];
    floats n = p[i + 12], o = p[i + 13];
    p[i] = a + 0.0f32;
    p[i + 1] = a; p[i + 2] = b; p[i + 3] = c; p[i + 4] = d;
    p[i + 5] = e; p[i + 6] = f; p[i + 7] = g; p[i + 8] = h;
    p[i + 9] = j; p[i + 10] = k; p[i + 11] = l; p[i + 12] = m;
    p[i + 13] = n; p[i + 14] = o;
}

global u32 test_entry() {
    u32 errors = 0u32;
    i16 data[101];
    for (uptr i = 0; i < 101; ++i) data[i] = (i16)i;
    choose(data, 101, 47, 8);
    for (uptr i = 0; i < 101; ++i) {
        if (data[i] != (i < 47 ? 8 : (i16)i)) errors |= 1u32;
    }
    words v = 1u32;
    words t = 0u32;
    if (sum(&v, &t) != 4u32 || t[3] != 1u32) errors |= 2u32;
    bytes p[15];
    for (uptr i = 0; i < 14; ++i) p[i] = (u8)(i + 3);
    insert_product(p, 0);
    for (uptr k = 0; k < 16; ++k) {
        if (p[0][k] != 12) errors |= 4u32;
        for (uptr i = 0; i < 14; ++i) {
            if (p[i + 1][k] != (u8)(i + 3)) errors |= 8u32;
        }
    }
    floats q[15];
    for (uptr i = 0; i < 14; ++i) q[i] = (f32)(i + 3);
    insert_sum(q, 0);
    for (uptr k = 0; k < 4; ++k) {
        if (q[0][k] != 3.0f32) errors |= 16u32;
        for (uptr i = 0; i < 14; ++i) {
            if (q[i + 1][k] != (f32)(i + 3)) errors |= 32u32;
        }
    }
    return errors;
}
