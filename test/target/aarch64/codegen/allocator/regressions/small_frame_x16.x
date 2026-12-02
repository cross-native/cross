// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep many short lived values in a function with a small frame.
global u32 counters[32];
[[noinline]] global u32 perturb(in u32 x) { return x ^ counters[x & 31u32]; }

[[noinline]] global u32 update(in u32 n) {
    u32 acc = 0u32;
    u32 s0_0 = counters[0] + acc;
    u32 s0_1 = counters[1] + acc;
    u32 s0_2 = counters[2] + acc;
    u32 s0_3 = counters[3] + acc;
    u32 s0_4 = counters[4] + acc;
    u32 s0_5 = counters[5] + acc;
    u32 s0_6 = counters[6] + acc;
    u32 s0_7 = counters[7] + acc;
    u32 s0_8 = counters[8] + acc;
    u32 s0_9 = counters[9] + acc;
    for (u32 i = 0u32; i < n; ++i) {
        const u32 t = perturb(i + 0u32);
        s0_0 = s0_0 * 3u32 + (s0_1 ^ t);
        s0_1 = s0_1 * 5u32 + (s0_2 ^ t);
        s0_2 = s0_2 * 7u32 + (s0_3 ^ t);
        s0_3 = s0_3 * 9u32 + (s0_4 ^ t);
        s0_4 = s0_4 * 11u32 + (s0_5 ^ t);
        s0_5 = s0_5 * 13u32 + (s0_6 ^ t);
        s0_6 = s0_6 * 15u32 + (s0_7 ^ t);
        s0_7 = s0_7 * 17u32 + (s0_8 ^ t);
        s0_8 = s0_8 * 19u32 + (s0_9 ^ t);
        s0_9 = s0_9 * 21u32 + (s0_0 ^ t);
    }
    acc = acc + s0_0 + s0_1 + s0_2 + s0_3 + s0_4 + s0_5 + s0_6 + s0_7 + s0_8 + s0_9;
    u32 s1_0 = counters[7] + acc;
    u32 s1_1 = counters[8] + acc;
    u32 s1_2 = counters[9] + acc;
    u32 s1_3 = counters[10] + acc;
    u32 s1_4 = counters[11] + acc;
    u32 s1_5 = counters[12] + acc;
    u32 s1_6 = counters[13] + acc;
    u32 s1_7 = counters[14] + acc;
    u32 s1_8 = counters[15] + acc;
    u32 s1_9 = counters[16] + acc;
    for (u32 i = 0u32; i < n; ++i) {
        const u32 t = i * 4u32;
        s1_0 = s1_0 * 3u32 + (s1_1 ^ t);
        s1_1 = s1_1 * 5u32 + (s1_2 ^ t);
        s1_2 = s1_2 * 7u32 + (s1_3 ^ t);
        s1_3 = s1_3 * 9u32 + (s1_4 ^ t);
        s1_4 = s1_4 * 11u32 + (s1_5 ^ t);
        s1_5 = s1_5 * 13u32 + (s1_6 ^ t);
        s1_6 = s1_6 * 15u32 + (s1_7 ^ t);
        s1_7 = s1_7 * 17u32 + (s1_8 ^ t);
        s1_8 = s1_8 * 19u32 + (s1_9 ^ t);
        s1_9 = s1_9 * 21u32 + (s1_0 ^ t);
    }
    acc = acc + s1_0 + s1_1 + s1_2 + s1_3 + s1_4 + s1_5 + s1_6 + s1_7 + s1_8 + s1_9;
    return acc;
}

global u64 fz_out[1];
global u64 fz_count = 1u64;
[[abi("aapcs64")]] global void fz_run() {
    for (u32 i = 0u32; i < 32u32; ++i) counters[i] = i * 19u32 + 7u32;
    fz_out[0] = update(3u32);
}
