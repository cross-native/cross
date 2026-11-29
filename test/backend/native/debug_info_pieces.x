// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 checkpoint;

struct Words { u64 left; u64 right; };

[[noinline]] global u32 wide_parts(in u128 initial, in u32 rounds) {
    u128 total = initial;
    for (u32 step = 0; step < rounds; ++step) {
        checkpoint = step;
        total = (total ^ ((u128)(step + 1) << 64)) + step + 1;
    }
    return (u32)(total >> 64) + (u32)total;
}

[[noinline]] global u32 record_parts(in struct Words input, in u32 rounds) {
    struct Words result;
    result.left = input.left;
    result.right = input.right;
    for (u32 step = 0; step < rounds; ++step) {
        checkpoint = step;
        result.left = result.left + step + 1;
        result.right = result.right ^ (step + 1);
    }
    return result.left + result.right;
}

global u32 entry(in u32 seed) {
    struct Words word;
    word.left = seed;
    word.right = seed + 30;
    return wide_parts(((u128)(seed + 15) << 64) | seed, 3) + record_parts(word, 3);
}
