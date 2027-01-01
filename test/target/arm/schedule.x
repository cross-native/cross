// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 chains(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f) {
    return (a * b + c) * a + (d * e + f) * d;
}

[[noinline]] global f32 sums(f32 a, f32 b, f32 c, f32 d, f32 e, f32 f) {
    return ((a + b) - c) * a + ((d + e) - f) * d;
}

[[noinline]] global u32 bytes(u8 *a, u8 *b, u8 *c, u32 x) {
    return ((a[0] + 7u32) * (b[1] + 5u32) + c[2]) ^ x;
}

[[noinline]] global i32 streams(u8 *p, u8 *q, u8 *r, u32 i) {
    i32 x = (i32)p[i] << 18;
    i32 y = (i32)q[i] - 90;
    i32 z = (i32)r[i] - 170;
    i32 a = x + y * 293857;
    i32 b = x - y * 123011;
    return (a + b * z) >> 9;
}

[[noinline]] global i32 direct(u8 *p, u8 *q, u8 *r) {
    i32 x = (i32)p[0] << 18;
    i32 y = (i32)q[0] - 90;
    i32 z = (i32)r[0] - 170;
    i32 a = x + y * 293857;
    i32 b = x - y * 123011;
    return (a + b * z) >> 9;
}

[[noinline]] global u32 spaced(u32 *p) {
    return (p[0] + 3u32 + p[3]) ^ p[6];
}

[[noinline]] global f32 channel(u32 a, u32 b) {
    return (f32)a + (f32)b;
}

global i32 test_main() {
    if (channel(3, 4) != 7) return 6;
    u32 words[7] = {12, 0, 0, 9, 0, 0, 5};
    if (spaced(words) != 29) return 5;
    u8 p[3] = {1, 2, 3};
    if (chains(1, 2, 3, 4, 5, 6) != 109) return 1;
    if (sums(1, 2, 3, 4, 5, 6) != 12) return 2;
    u8 data[3] = {4, 92, 171};
    if (streams(data, data + 1, data + 2, 0) != 4763) return 3;
    if (direct(data, data + 1, data + 2) != 4763) return 4;
    return bytes(p, p, p, 4) != 63;
}
