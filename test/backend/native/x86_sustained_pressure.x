// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 fold_triples(in u32 *x) {
    u32 a0 = x[0] * 17u32 + x[1] * 20u32 + x[2] * 23u32;
    u32 b0 = (x[0] ^ x[1] ^ x[2]) * 31u32;
    u32 a1 = x[3] * 18u32 + x[4] * 21u32 + x[5] * 24u32;
    u32 b1 = (x[3] ^ x[4] ^ x[5]) * 36u32;
    u32 a2 = x[6] * 19u32 + x[7] * 22u32 + x[8] * 25u32;
    u32 b2 = (x[6] ^ x[7] ^ x[8]) * 41u32;
    u32 a3 = x[9] * 20u32 + x[10] * 23u32 + x[11] * 26u32;
    u32 b3 = (x[9] ^ x[10] ^ x[11]) * 46u32;
    u32 a4 = x[12] * 21u32 + x[13] * 24u32 + x[14] * 27u32;
    u32 b4 = (x[12] ^ x[13] ^ x[14]) * 51u32;
    u32 a5 = x[15] * 22u32 + x[16] * 25u32 + x[17] * 28u32;
    u32 b5 = (x[15] ^ x[16] ^ x[17]) * 56u32;
    u32 a6 = x[18] * 23u32 + x[19] * 26u32 + x[20] * 29u32;
    u32 b6 = (x[18] ^ x[19] ^ x[20]) * 61u32;
    return (a0 ^ a1 ^ a2 ^ a3 ^ a4 ^ a5 ^ a6) + (b0 ^ b1 ^ b2 ^ b3 ^ b4 ^ b5 ^ b6);
}

global u32 test_entry() {
    u32 values[21];
    u32 state = 123u32;
    for (u32 trial = 0u32; trial < 17u32; ++trial) {
        for (u32 i = 0u32; i < 21u32; ++i) {
            state = state * 1664525u32 + 1013904223u32;
            values[i] = state;
        }
        u32 a = 0u32, b = 0u32;
        for (u32 i = 0u32; i < 7u32; ++i) {
            u32 sum = 0u32, bits = 0u32;
            for (u32 j = 0u32; j < 3u32; ++j) {
                u32 x = values[3u32 * i + j];
                sum += x * (17u32 + i + 3u32 * j);
                bits ^= x;
            }
            a ^= sum;
            b ^= bits * (31u32 + 5u32 * i);
        }
        if (fold_triples(values) != a + b) return trial + 1u32;
    }
    return 0u32;
}
