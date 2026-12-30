// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 cell[64]; static u32 calls;

[[noinline]] static u32 help0(u32 x) {
    calls += x & 3;
    return x * 5 + calls;
}
static u8 code_0[64];

[[noinline]] static u32 vm_0(u32 a, u32 b, u32 *mem, const u8 *pc, const u8 *end, u32 steps) {
    u8 v0 = (u8)(a * 79 + b + 0);
    i16 v1 = (i16)(a * 61 + b + 1);
    i64 v2 = (i64)(a * 12 + b + 2);
    u32 v3 = (u32)(a * 1 + b + 3);
    u32 v4 = (u32)(a * 1 + b + 4);
    i32 v5 = (i32)(a * 24 + b + 5);
    u32 v6 = (u32)(a * 87 + b + 6);
    i64 v7 = (i64)(a * 57 + b + 7);
    u32 v8 = (u32)(a * 19 + b + 8);
    u32 v9 = (u32)(a * 66 + b + 9);
    i64 v10 = (i64)(a * 88 + b + 10);
    u32 v11 = (u32)(a * 80 + b + 11);
    u32 hidden = 0; const u8 *base = pc;
    while (steps-- != 0) {
        switch (*pc++) {
        case 4:
            v6 = (u32)(29 & (u32)v8);
        case 5:
            mem[mem[hidden & 63] & 63] = (u32)v2;
            break;
        case 6:
            for (u32 z = (u32)v10 & 3; z != 0; --z) hidden = hidden * 7 + (u32)v6;
            hidden = help0((u32)v8); // Inspect hidden here.
        case 7:
            hidden += (u32)(v4 != 0) + 168;
        case 8:
            hidden += (u32)(v0 != 0) + mem[hidden & 63];
            break;
        case 9:
            v7 = (i64)((u32)v9 | mem[hidden & 63]);
        }
    }
    return hidden * 31 + (u32)v0 * 31 + (u32)v1 * 31 + (u32)v2 * 31 +
           (u32)v3 * 31 + (u32)v4 * 31 + (u32)v5 * 31 + (u32)v6 * 31 +
           (u32)v7 * 31 + (u32)v8 * 31 + (u32)v9 * 31 + (u32)v10 * 31 +
           (u32)v11 + (u32)(pc - base);
}

[[noinline]] global u32 drive(u32 a, u32 b, u32 c) {
    u32 s = c | 1;
    for (u32 i = 0; i < 64; ++i) {
        s = s * 1664525 + 1013904223;
        code_0[i] = (u8)((s >> 16) % 11);
        cell[i] = s;
    }
    return vm_0(a, b, cell, code_0, code_0 + 64, 300) + calls;
}
