// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 argument_seen;
global volatile f32 square_root;

[[noinline, runtime_only]]
global void observe(in u32 x, in u32 y) {
    argument_seen = 3u32 * x + y;
}

[[noinline, runtime_only]]
global u32 digest(in const u32 *key, in const u32 *data, in u32 size, in f32 square) {
    f32 root;
    $::_sqrt(root, square);
    square_root = root;
    observe(size, key[0]);
    u32 k0 = key[0];
    u32 k1 = key[1];
    u32 k2 = key[2];
    u32 k3 = key[3];
    u32 k4 = key[4];
    u32 k5 = key[5];
    u32 k6 = key[6];
    u32 k7 = key[7];
    u32 k8 = key[8];
    u32 k9 = key[9];
    u32 k10 = key[10];
    u32 k11 = key[11];
    u32 k12 = key[12];
    u32 k13 = key[13];
    u32 k14 = key[14];
    u32 k15 = key[15];
    u32 sum = 0u32;
    for (u32 i = 0u32; i < size; ++i) {
        const u32 w = data[i];
        sum += ((w + k0) ^ k1) & ((w | k2) - k3);
        sum += ((w + k4) ^ k5) & ((w | k6) - k7);
        sum += ((w + k8) ^ k9) & ((w | k10) - k11);
        sum += ((w + k12) ^ k13) & ((w | k14) - k15);
    }
    return sum;
}

global i32 test_entry() {
    u32 keys[16];
    u32 samples[5] = {2u32, 17u32, 4u32, 61u32, 26u32};
    for (u32 i = 0u32; i < 16u32; ++i) keys[i] = 5u32 * i + 7u32;
    u32 sum = 0u32;
    for (u32 i = 0u32; i < 5u32; ++i) {
        u32 word = samples[i];
        for (u32 j = 0u32; j < 16u32; j += 4u32) {
            const u32 left = (word + keys[j]) ^ keys[j + 1u32];
            const u32 right = (word | keys[j + 2u32]) - keys[j + 3u32];
            sum += left & right;
        }
    }
    if (digest(keys, samples, 5u32, 81.0f32) != sum) return 1;
    if (square_root != 9.0f32 || argument_seen != 22u32) return 2;
    return 0;
}
