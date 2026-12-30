// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 transform(u32 x);
global u32 dispatch(u32 *a, const u8 *pc, const u8 *end, u32 remaining) {
    const u8 *base = pc;
    u32 v0 = a[0];
    u32 v1 = a[1];
    u32 v2 = a[2];
    u32 v3 = a[3];
    u32 v4 = a[4];
    u32 v5 = a[5];
    u32 v6 = a[6];
    u32 v7 = a[7];
    u32 v8 = a[8];
    u32 v9 = a[9];
    u32 v10 = a[10];
    u32 v11 = a[11];
    u32 v12 = a[12];
    u32 v13 = a[13];
    u32 v14 = a[14];
    u32 v15 = a[15];
    while (remaining-- != 0) {
        if (pc >= end) pc = base;
        switch (*pc++) {
        case 0: v0 += transform(v1); break;
        case 1: v1 += remaining; break;
        case 2: v2 += v12; break;
        case 3: v3 += remaining; break;
        case 4: v4 += v4; break;
        case 5: v5 += v3; break;
        case 6: v6 += v13; break;
        case 7: v7 += transform(v8); break;
        case 8: v8 += v10; break;
        case 9: v9 += v0; break;
        case 10: v10 += v2; break;
        case 11: v11 += v3; break;
        case 12: v12 += transform(v12); break;
        case 13: v13 += v3; break;
        case 14: v14 += transform(v0); break;
        case 15: v15 += v13; break;
        }
    }
    return v0 + v1 + v2 + v3 + v4 + v5 + v6 + v7 + v8 + v9 + v10 + v11 + v12 + v13 + v14 + v15;
}
