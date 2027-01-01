// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global void put(u32 a, u32 b, u32 c, u32 *p) {
    p[1] = a;
    p[2] = b;
    p[3] = c;
}
[[noinline]] global u32 combine(u32 a, u32 b, u32 c) {
    return a + 7 * b + 11 * c;
}
[[noinline]] global u32 get(u32 x, u32 y, u32 z, const u32 *p) {
    return combine(p[1], p[2], p[3]);
}
[[noinline]] global u64 words(u32 x, u32 y, const u64 *p) {
    return p[2];
}
[[noinline]] global void write(u64 x, u64 *p) {
    p[2] = x;
}
[[noinline]] global u32 visit(u32 a, u32 b, u32 c, const u32 *p) {
    return combine(a, b, c) ^ *p;
}
[[noinline]] global u32 stride(const u32 *p, u32 n) {
    u32 s = 0;
    do {
        s += p[0] ^ p[3];
        p += 2;
    } while (--n);
    return s;
}
global u32 data[8] = {2, 3, 4, 5, 6, 7, 8, 9};
global u64 pair[3];

[[noinline]] global void predict(u8 *dst, const u8 *raw, const u8 *top, i32 step, i32 n) {
    for (i32 i = step; i < n; ++i) {
        i32 a = dst[i-step], b = top[i], c = top[i-step];
        i32 t = 3*c - (a+b);
        i32 low = a < b ? a : b;
        i32 high = a < b ? b : a;
        i32 x = high <= t ? low : c;
        dst[i] = (u8)(raw[i] + (t <= low ? high : x));
    }
}

global i32 test_main() {
    u8 dst[6] = {2, 4};
    u8 raw[6] = {0, 0, 1, 2, 9, 8};
    u8 top[6] = {9, 1, 5, 7, 2, 3};
    predict(dst, raw, top, 2, 6);
    if (dst[2] != 3 || dst[3] != 9 || dst[4] != 11 || dst[5] != 11) return 5;
    put(11, 12, 13, data);
    if (get(0, 0, 0, data) != 238) return 1;
    write(0x21436587abcdef01u64, pair);
    if (words(3, 4, pair) != 0x21436587abcdef01u64) return 2;
    if (visit(11, 12, 13, data) != 236) return 3;
    if (stride(data, 3) != ((2 ^ 13) + (12 ^ 7) + (6 ^ 9))) return 4;
    return 0;
}
