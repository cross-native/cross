// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global void limits(u8 *dest, const u32 *a, const u32 *b, i32 n, u32 cap, i32 stride, const u32 *c) {
    for (i32 i = 0; i < n; i = i + 1) {
        u32 x = a[i] + b[i];
        u32 y = b[i] + cap;
        u32 z = a[i] ^ (b[i] + c[i]);
        u32 first = x > cap ? cap : x;
        u32 second = y > cap ? cap : y;
        u32 third = z > cap ? cap : z;
        dest[0] = (u8)first;
        dest[1] = (u8)second;
        dest[2] = (u8)third;
        dest = dest + stride;
    }
}

global u32 test_main() {
    u8 dest[8] = {};
    u32 p[2] = {1, 7};
    u32 q[2] = {2, 6};
    u32 r[2] = {3, 4};
    limits(dest, p, q, 2, 8, 4, r);
    if (dest[0] != 3 || dest[1] != 8 || dest[2] != 4 || dest[3] != 0 ||
        dest[4] != 8 || dest[5] != 8 || dest[6] != 8 || dest[7] != 0) return 1;
    return 0;
}
