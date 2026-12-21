// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#define LIMIT(v) if ((u32)(v) > 255u32) (v) = (v) < 0 ? 0 : 255

[[noinline]] global void four(u8 *p, i32 a, i32 b, i32 c, i32 d) {
    LIMIT(a);
    LIMIT(b);
    LIMIT(c);
    LIMIT(d);
    p[0] = (u8)a;
    p[1] = (u8)b;
    p[2] = (u8)c;
    p[3] = (u8)d;
}

[[noinline]] global void tagged(u8 *p, i32 a, i32 b, i32 c) {
    LIMIT(a);
    LIMIT(b);
    LIMIT(c);
    p[1] = (u8)c;
    p[2] = 201;
    p[3] = (u8)a;
    p[4] = (u8)b;
}

[[noinline]] global void separate(volatile u8 *p, i32 a, i32 b, i32 c) {
    LIMIT(a);
    LIMIT(b);
    LIMIT(c);
    p[0] = (u8)a;
    p[1] = (u8)b;
    p[2] = (u8)c;
    p[3] = 0;
}

[[noinline]] global u8 observe(u8 *p, u8 *q, i32 a, i32 b, i32 c) {
    LIMIT(a);
    LIMIT(b);
    LIMIT(c);
    p[0] = (u8)a;
    u8 value = *q;
    p[1] = (u8)b;
    p[2] = (u8)c;
    p[3] = 255;
    return value;
}

[[noinline]] global void gap(u8 *p, i32 a, i32 b, i32 c) {
    LIMIT(a);
    LIMIT(b);
    LIMIT(c);
    p[0] = (u8)a;
    p[1] = (u8)b;
    p[3] = (u8)c;
    p[4] = 0;
}

global i32 test_entry() {
    i32 values[12] = {(i32)0x80000000u32, -32769, -32768, -1, 0, 1,
                      127, 254, 255, 256, 32768, 2147483647};
    u8 expected[12] = {0, 0, 0, 0, 0, 1, 127, 254, 255, 255, 255, 255};
    u8 bytes[6] = {17, 0, 0, 0, 0, 42};
    for (i32 i = 0; i < 12; ++i) {
        i32 j = (i + 3) % 12, k = (i + 6) % 12, l = (i + 9) % 12;
        four(&bytes[1], values[i], values[j], values[k], values[l]);
        if (bytes[0] != 17 || bytes[5] != 42 || bytes[1] != expected[i] ||
            bytes[2] != expected[j] || bytes[3] != expected[k] || bytes[4] != expected[l]) return 1;
        tagged(bytes, values[i], values[j], values[k]);
        if (bytes[0] != 17 || bytes[5] != 42 || bytes[1] != expected[k] ||
            bytes[2] != 201 || bytes[3] != expected[i] || bytes[4] != expected[j]) return 2;
    }
    if (observe(bytes, bytes, 123, -1, 999) != 123) return 3;
    separate(bytes, 55, -10, 300);
    if (bytes[0] != 55 || bytes[1] || bytes[2] != 255 || bytes[3]) return 4;
    gap(bytes, 23, 24, 25);
    if (bytes[2] != 255 || bytes[3] != 25 || bytes[4]) return 5;
    return 0;
}
