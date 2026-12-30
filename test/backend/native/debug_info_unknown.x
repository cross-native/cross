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

[[noinline]] global u32 current_loop(u32 a, u32 b, u32 *mem, const u8 *pc, const u8 *end, u32 steps) {
    i16 v0 = (i16)(a * 83 + b + 0);
    i16 v3 = (i16)(a * 81 + b + 3);
    i64 v4 = (i64)(a * 38 + b + 4);
    u16 v6 = (u16)(a * 49 + b + 6);
    i16 v8 = (i16)(a * 42 + b + 8);
    u8 v10 = (u8)(a * 58 + b + 10);
    u32 v11 = (u32)(a * 35 + b + 11);
    u32 v12 = (u32)(a * 43 + b + 12);
    u64 v13 = (u64)(a * 60 + b + 13);
    u32 current = 0; const u8 *base = pc;
    while (steps-- != 0) {
        switch (*pc++) {
        case 0:
            v0 = (i16)help1(mem, (u32)v6);
        case 8:
            current = help0((u32)v8);
            break;
        case 9:
            current += (u32)(v12 != 0) + mem[current & 63];
            if (current > current) pc = base + (103 & 31);
            if ((u32)v4 > (u32)v3) pc = base + (current & 31); // Inspect current here.
            break;
        case 11:
            if (current == (u32)v13) pc = base + ((u32)v10 & 31);
            if (current == 32002) return current ^ (u32)v11;
        }
    }
}
