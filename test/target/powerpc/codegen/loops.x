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

[[noinline]] global u32 masked_dispatch(u32 key, u32 x) {
    u32 tag = (key >> 3) & 15u32;
    if (tag == 0u32) return x;
    if (tag == 1u32) return x + 2u32;
    if (tag == 2u32) return x ^ 7u32;
    if (tag == 3u32) return x >> 1;
    if (tag == 4u32) return x - 3u32;
    if (tag == 5u32) return x * 4u32;
    if (tag == 6u32) return ~x;
    if (tag == 7u32) return x | 5u32;
    if (tag == 8u32) return x & 9u32;
    return 23u32;
}

struct Step { u32 op; u32 operand; u32 extra; };

[[noinline]] global u32 interpret(struct Step *code, u32 count) {
    u32 x = 0u32;
    for (u32 i = 0u32; i < count; i++) {
        u32 op = code[i].op & 15u32;
        u32 arg = code[i].operand;
        if (op == 0u32) x += arg;
        else if (op == 1u32) x -= arg;
        else if (op == 2u32) x *= arg;
        else if (op == 3u32) x ^= arg;
        else if (op == 4u32) x &= arg;
        else if (op == 5u32) x |= arg;
        else if (op == 6u32) x >>= 1;
        else if (op == 7u32) x <<= 1;
        else if (op == 8u32) x = code[arg].operand;
        else x += code[i].extra;
    }
    return x;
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
    if (masked_dispatch(0xffffffffu32, 4u32) != 23u32 || masked_dispatch(42u32, 7u32) != 28u32) return 5;
    struct Step code[4] = {{8u32, 2u32, 0u32}, {18u32, 3u32, 0u32}, {3u32, 5u32, 0u32}, {15u32, 0u32, 6u32}};
    if (interpret(code, 4u32) != 16u32) return 6;
    return 0;
}
