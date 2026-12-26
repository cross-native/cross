// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Two records that fill all vector registers trade places on every pass, so
// the loop's edge has only exchanges and no register to spare.
struct block { u32 words[64]; };
static struct block blocks[4];

[[noinline, runtime_only]] global u32 weigh(const struct block *p) {
    u32 sum = 0;
    for (u32 i = 0; i < 64; ++i) sum = sum * 31 + p->words[i];
    return sum;
}

[[noinline, runtime_only]] global u32 trade(u32 a, u32 b) {
    struct block first = blocks[a], second = blocks[b];
    for (u32 i = 0; i < 3; ++i) {
        struct block held = second;
        second = first;
        first = held;
    }
    return weigh(&first) * 5 + weigh(&second);
}

[[noinline, runtime_only]] global u32 trade_often(u32 a, u32 b, u32 count) {
    struct block first = blocks[a], second = blocks[b];
    for (u32 i = 0; i < count; ++i) {
        struct block held = second;
        second = first;
        first = held;
    }
    return weigh(&first) * 5 + weigh(&second);
}

global u32 test_main() {
    for (u32 i = 0; i < 4; ++i)
        for (u32 j = 0; j < 64; ++j) blocks[i].words[j] = i * 1000003 + j * j * 77;
    u32 one = weigh(&blocks[1]), three = weigh(&blocks[3]);
    if (trade(1, 3) != three * 5 + one) return 1;
    if (trade_often(1, 3, 4) != one * 5 + three) return 2;
    return trade_often(1, 3, 7) != three * 5 + one ? 3 : 0;
}
