// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 cell[64]; static u32 calls;

[[noinline]] static u32 help0(u32 x) {
    calls += x & 3;
    return x * 5 + calls;
}
static u8 code_0[64];

[[noinline]] static u32 vm_0(u32 a, u32 b, u32 *mem, const u8 *pc, const u8 *end, u32 steps) {
    u8 v0 = (u8)(a * 11 + b + 0);
    i16 v1 = (i16)(a * 16 + b + 1);
    u16 v2 = (u16)(a * 98 + b + 2);
    u64 v3 = (u64)(a * 87 + b + 3);
    i16 v4 = (i16)(a * 36 + b + 4);
    u64 v5 = (u64)(a * 9 + b + 5);
    i64 v6 = (i64)(a * 44 + b + 6);
    u64 v7 = (u64)(a * 60 + b + 7);
    i32 hold = (i32)(a * 77 + b + 8);
    u8 v9 = (u8)(a * 51 + b + 9);
    u64 v10 = (u64)(a * 86 + b + 10);
    u16 v11 = (u16)(a * 45 + b + 11);
    u32 v12 = (u32)(a * 68 + b + 12);
    u64 v13 = (u64)(a * 58 + b + 13);
    u32 acc = 0; const u8 *base = pc;
    while (steps-- != 0) {
        if (pc >= end) pc = base;
        switch (*pc++) {
        case 1:
            if (38 < steps) pc = base + (steps & 31);
            v5 = (u64)((u32)v9 * acc);
            v4 = (i16)((u32)v12 ^ acc);
            acc = help0((u32)v10);
            v0 = (u8)(mem[acc & 63] ^ mem[acc & 63]);
        case 4:
            v2 = (u16)(36 ^ acc);
            break;
        case 5:
            v7 = (u64)((u32)v13 - (u32)v5);
            hold = (i32)((u32)v5 - steps); // Inspect hold here.
            if (acc == 9075) return acc ^ (u32)v9;
            break;
        case 6:
            v6 = (i64)(steps + (u32)v3);
            acc = help0(acc);
        case 7:
            v6 = (i64)(acc ^ (u32)v2);
        }
    }
    return acc * 31 + (u32)v0 * 31 + (u32)v1 * 31 + (u32)v2 * 31 +
           (u32)v3 * 31 + (u32)v4 * 31 + (u32)v5 * 31 + (u32)v6 * 31 +
           (u32)v7 * 31 + (u32)hold * 31 + (u32)v9 * 31 + (u32)v10 * 31 +
           (u32)v11 * 31 + (u32)v12 * 31 + (u32)v13 + (u32)(pc - base);
}

[[noinline]] global u32 drive(u32 a, u32 b, u32 c) {
    u32 s = c | 1;
    for (u32 i = 0; i < 64; ++i) {
        s = s * 1664525 + 1013904223;
        code_0[i] = (u8)((s >> 16) % 9);
        cell[i] = s;
    }
    return vm_0(a, b, cell, code_0, code_0 + 64, 300) + calls;
}
