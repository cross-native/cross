// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The frame of `distant` reaches past 64 KB, so its spilled values lie beyond
// a displacement. The register that one of them borrows for a comparison into
// $at comes back before the branch reads $at: that reload cannot form its
// address there. `near` does the same work in a small frame.
struct record { u8 head[4]; u32 part : 10; i64 wide[4]; i16 mark; i8 tail; };
static i64 sums[33];
static i16 steps[33] = {-81, 2, -82, -62, 73, -81, 0, 10188, 8, 1, -151, 0, 3, 0, 3, 2, 2, 0, 3, 98, 2, -18, 2, 2, 3, -32268, 2, 3, 2556, 5713, 0, 112};
static u32 words[33] = {0, 3, 2, 1771924413, 3, 2, 1192406328, 2, 3, 2, 197, 0, 1925948754, 2, 242642876, 3, 3, 69, 0, 0, 161, 0xaa19faa9, 1941098783, 2, 172, 2};
static i32 picked[16];
static i16 halves[32];
static i32 other;
static u32 factor;
static struct record records[3][2];
static const i32 table[8] = {2, -180, 1, 0, 3, 2, 121, 3};

static struct record copy(struct record r, u32 x) { return r; }

[[always_inline]] static u32 work(u32 a, u32 b, u32 c) {
    i16 *p = &halves[15];
    for (u8 i = 2; i != 4; i++) {
        struct record r = copy(records[a % 3][i - 2], (u32)(13 | 5));
        for (u32 j = 1; j <= 31; j++) {
            a += (sums[j] ^ steps[j]);
        }
        for (i32 j = 0; j <= 5; ++j) {
            u32 k = 0;
            p[1] += ((factor * 0xa) | 0x10);
            words[j] = (u32)((factor * 100) >> 26);
            halves[k + j] = (i16)b;
            i32 n = (i32)((i & 3) + 2);
            for (i32 l = 2; l < n; l += 4) {
                p[l + j] &= words[l];
                picked[11] = (i32)(((c / (a | 1)) >= p[4]) ? ((b & 16) ? table[j] : other) : (b ^ a));
                a += (i64)((u64)sums[0xd] - (u64)words[l]);
            }
            sums[j] = (picked[j] ^ picked[j]);
        }
        c += (i32)((u32)table[i + 1] * (u32)steps[i]);
    }
    return ((u32)a ^ (u32)b ^ (u32)c);
}

[[noinline, runtime_only]] global u32 distant(u32 a, u32 b, u32 c) {
    volatile u8 bytes[70000];
    bytes[69999] = 1;
    return work(a, b, c);
}

[[noinline, runtime_only]] global u32 near(u32 a, u32 b, u32 c) { return work(a, b, c); }

[[noinline, runtime_only]] global void reset(u32 v) {
    for (u32 i = 0; i < 33; ++i) { sums[i] = v * i; words[i] = v ^ i; }
    for (u32 i = 0; i < 32; ++i) halves[i] = (i16)(v * 3 + i);
    for (u32 i = 0; i < 16; ++i) picked[i] = 0;
    factor = v;
}

global i32 test_entry() {
    for (u32 v = 0; v < 24; ++v) {
        reset(v);
        u32 first = near(v * 77, v, 0x80000000u32 >> v);
        i32 chosen = picked[11];
        reset(v);
        if (distant(v * 77, v, 0x80000000u32 >> v) != first || picked[11] != chosen) return 1;
    }
    return 0;
}
