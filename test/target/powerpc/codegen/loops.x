// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 countdown(u32 count, volatile u32 *limit) {
    u32 steps = 0u32;
    while (count != 0u32) {
        if (steps == *limit) break;
        steps++;
        count--;
    }
    return steps;
}

[[noinline]] global void move_words(u32 *dst, u32 *src, u32 count) {
    while (count != 0u32) {
        *dst++ = *src++ + 1u32;
        count--;
    }
}

[[noinline]] global u32 walk(u32 **links, u32 count) {
    u32 sum = 0u32;
    while (count != 0u32) {
        u32 *p = *links++;
        sum += *p;
        *p = sum;
        count--;
    }
    return sum;
}

global i32 test() {
    volatile u32 limit = 5u32;
    if (countdown(0u32, &limit) != 0u32 || countdown(1u32, &limit) != 1u32 ||
        countdown(0xffffffffu32, &limit) != 5u32) return 1;
    u32 words[9] = {3u32};
    move_words(words + 1, words, 8u32);
    if (words[8] != 11u32) return 2;
    move_words(words, words, 9u32);
    if (words[0] != 4u32 || words[8] != 12u32) return 3;
    u32 *links[4] = {words, words + 8, words, words + 8};
    if (walk(links, 4u32) != 36u32 || words[0] != 20u32) return 4;
    return 0;
}
