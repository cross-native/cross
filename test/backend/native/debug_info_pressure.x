// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 use(u32 p0, u32 p1, u32 p2, u32 p3, u32 p6, u32 p7, u32 p10,
               u32 p11, u32 p13, u32 p14, u32 p15, u32 p16, u32 p17, u32 p18);
global volatile u32 inputs[16];
global u32 stress(u32 first, u32 second, u32 third) {
    u32 v0 = inputs[0];
    u32 v1 = inputs[1];
    u32 v2 = inputs[2];
    u32 v3 = inputs[3];
    u32 v4 = inputs[4];
    u32 v5 = inputs[5];
    u32 v6 = inputs[6];
    u32 v7 = inputs[7];
    u32 v8 = inputs[8];
    u32 v9 = inputs[9];
    u32 v10 = inputs[10];
    u32 r0 = use(v7, v2, v10, v1, v9, v0, v8, v7, v8, v5, v0, v6, v6, v3);
    u32 r1 = use(v6, v1, v10, v4, v2, v7, v4, v3, v4, v4, v1, v0 + v9, v9, v9);
    u32 r2 = use(v10, v9, v2, v10, r0, v6, v4, v1, v4, v1, v5, v9, v5, v0);
    u32 r3 = use(v7, v5, v7, r0, r1, v9, v4, v6, v8, v4, v0, v7, v4, v2);
    u32 r4 = use(v8 + v2, v10 ^ v7, r3, v10 ^ v3, v9, v2 + v2,
                 v1, r3 ^ r2, v10 ^ r0, v5, v4, v10 + r0, v4, v10);
    return r0 + r1 + r2 + r3 + r4;
}
