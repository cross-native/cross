// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A doubleword constant of one instruction names the staging registers that
// a longer one would write. It moves to the front of its block for the delay
// slot of a branch, past a read of such a register. The block that branches
// there must still see the register in use and not write it in its own slot.
struct record { u32 words[5]; u64 wide; u32 part : 16; i16 flag; u8 tail; i64 last; };
static i64 keys[16] = {2, 1, 0x5d1c689c2e43e3d0, 2, 0, 9, 2, 7, 2, 1, 5, 23, 2, 5, 3, 11};
static u64 scale[16];
static u32 indices[12];
static i32 factor[12], product[16], mixed[20];
static const u32 masks[8] = {0};
static struct record records[5];
static u32 seen;
static volatile u32 trace;

[[abi("o32"), noinline, runtime_only]] global u32 walk(u32 a, u32 b, u32 c) {
    u32 unused[24] = {0};
    for (i64 i = 7 - 1; i >= 0; i--) {
        product[0] = (factor[0] * scale[i * 2 + 1]);
        seen = (records[4].flag != b);
        switch ((indices[11] / 1000) & 7) {
        case 0:
            switch ((keys[i * 2 + 1] - (u64)b) & 15) {
            case 4:
                c = (u32)1;
            }
        case 1:
            trace = (i16)1;
        break;
        default: {
            for (i32 j = 2; j != 5; j += 1) {
                mixed[j + 1] ^= (product[indices[j] & 15] % 0x2);
                factor[0] = (scale[j] & masks[j]);
            }
        }
        }
    }
    return ((u32)a ^ (u32)b ^ (u32)c) ^ (u32)(i32)unused[1];
}

[[noinline, runtime_only]] global void set(u32 i, u32 v) {
    keys[i] += v;
    indices[i] = v;
    scale[i] = v;
    records[4].flag = (i16)v;
}

[[noinline, runtime_only]] global u32 expected(u32 a, u32 b, u32 c) {
    for (u32 i = 0; i < 7; ++i)
        if ((((u32)keys[i * 2 + 1] - b) & 15) == 4) return a ^ b ^ 1;
    return a ^ b ^ c;
}

global i32 test_entry() {
    set(11, 0);
    for (u32 b = 0; b < 32; ++b)
        if (walk(b * 7, b, 100 + b) != expected(b * 7, b, 100 + b)) return 1;
    return seen > 1;
}
