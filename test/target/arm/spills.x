// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 touch(u8 *p, u32 index) {
    p[index] = 7;
    return p[index];
}

[[noinline]] global u32 pressure(volatile u32 *p, u32 n) {
    u8 work[5000];
    u32 a = p[0], b = p[1], c = p[2], d = p[3], e = p[4], f = p[5];
    u32 g = p[6], h = p[7], i = p[8], j = p[9], k = p[10], l = p[11];
    u32 v = touch(work, n);
    return v + work[n] + (a ^ (b + (c ^ (d + (e ^ (f + (g ^ (h + (i ^ (j + (k ^ l)))))))))));
}

global u32 inputs[12] = {1,2,3,4,5,6,7,8,9,10,11,12};
global i32 test_main() { return pressure(inputs, 4901) != 62; }
