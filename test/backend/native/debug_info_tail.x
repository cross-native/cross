// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 cell[64]; static u32 calls;

[[noinline]] static u32 help0(u32 x) {
    calls += x & 3;
    return x * 5 + calls;
}

[[noinline]] static u32 help1(u32 *p, u32 i) {
    p[i & 63] += i;
    return p[(i + 7) & 63];
}

[[noinline]] global u32 updated_loop(u32 a, u32 b, u32 *mem, const u8 *pc, const u8 *end, u32 steps) {
    u32 v0 = (u32)(a * 61 + b + 0);
    i64 v1 = (i64)(a * 70 + b + 1);
    u32 v2 = (u32)(a * 94 + b + 2);
    i32 v3 = (i32)(a * 57 + b + 3);
    i64 v4 = (i64)(a * 92 + b + 4);
    u8 v5 = (u8)(a * 61 + b + 5);
    u16 v6 = (u16)(a * 52 + b + 6);
    u8 v7 = (u8)(a * 95 + b + 7);
    u32 v8 = (u32)(a * 95 + b + 8);
    i16 v9 = (i16)(a * 9 + b + 9);
    u32 updated = (u32)(a * 17 + b + 10);
    u16 v11 = (u16)(a * 42 + b + 11);
    u16 v12 = (u16)(a * 7 + b + 12);
    u32 acc = 0; const u8 *base = pc;
    while (steps-- != 0) {
        switch (*pc++) {
        case 3:
            if (acc == 14696) return acc ^ (u32)v8;
            acc = help0(191);
            break;
        case 8:
            updated = (u32)help1(mem, (u32)v3);
            updated = (u32)(acc & acc);
            continue; // Inspect updated here.
        case 9:
            v0 = (u32)((u32)v3 * (u32)v11);
        case 12:
            v3 = (i32)(acc | mem[acc & 63]);
            if (176 < (u32)v2) pc = base + (acc & 31);
        case 22:
            v4 = (i64)((u32)v6 + mem[acc & 63]);
        case 23:
            v8 = (u32)help1(mem, (u32)v0);
        }
    }
    return acc * 31 + (u32)v0 * 31 + (u32)v1 * 31 + (u32)v2 * 31 +
           (u32)v3 * 31 + (u32)v4 * 31 + (u32)v5 * 31 + (u32)v6 * 31 +
           (u32)v7 * 31 + (u32)v8 * 31 + (u32)v9 * 31 + (u32)updated * 31 +
           (u32)v11 * 31 + (u32)v12 + (u32)(pc - base);
}
