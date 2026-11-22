// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads and the instructions that read their results: a word load beside
// independent shifts that could fill a long delay, and a chain of loads
// whose addresses each come from the load before. test_entry returns zero
// when every result matches values computed by hand; load_latency.cmake
// checks how far each load's first reader follows it.

struct link {
    const struct link *next;
    u32 value;
};

[[noinline, runtime_only]]
global u32 blend(in const u32 *p, in u32 a, in u32 b, in u32 c) {
    return (p[0] + a) ^ ((b << 3) - (c >> 2));
}

[[noinline, runtime_only]]
global u32 third(in const struct link *n) {
    return n->next->next->value;
}

global i32 test_entry() {
    const u32 words[2] = {0x12345678u32, 0xfffffff0u32};
    // 0x12345679 ^ (16 - 2), and 0x00000003 ^ (0xa8 - 0x40).
    if (blend(&words[0], 1u32, 2u32, 8u32) != 0x12345677u32) return 1;
    if (blend(&words[1], 19u32, 21u32, 256u32) != 0x0000006bu32) return 2;
    struct link ring[3];
    ring[0].next = &ring[1];
    ring[1].next = &ring[2];
    ring[2].next = &ring[0];
    ring[0].value = 10u32;
    ring[1].value = 20u32;
    ring[2].value = 30u32;
    if (third(&ring[0]) != 30u32) return 3;
    if (third(&ring[1]) != 10u32) return 4;
    if (third(&ring[2]) != 20u32) return 5;
    return 0;
}
