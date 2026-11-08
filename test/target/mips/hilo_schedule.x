// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Multiplies, multiply-highs, divisions, and remainders whose HI and LO
// reads scheduling may separate from their starts by independent work,
// also across a loop's test, keep their results. The expected values were
// computed independently; test_entry returns zero when all match.

static const u32 cases[17][6] = {
    {0x00000000u32, 0x00000001u32, 0x00000000u32, 0x00000000u32, 0x00000000u32, 0u32},
    {0x00000001u32, 0x00000001u32, 0x00000001u32, 0x00000004u32, 0x00000006u32, 1u32},
    {0x00000009u32, 0x0000000au32, 0x00000002u32, 0x00000045u32, 0x00000001u32, 9u32},
    {0x0000000au32, 0x0000000au32, 0x00000003u32, 0x0000000au32, 0x00000010u32, 1u32},
    {0x00000063u32, 0x0000000au32, 0x00000004u32, 0x00000054u32, 0x00000014u32, 18u32},
    {0x00003039u32, 0x00000007u32, 0x00000005u32, 0x0000070eu32, 0x000006f8u32, 15u32},
    {0x7fffffffu32, 0x00000003u32, 0x00000006u32, 0x2aaaaac5u32, 0x2aaaaac7u32, 46u32},
    {0x80000000u32, 0x00000003u32, 0x00000007u32, 0x2aaaaad0u32, 0xd555557bu32, 47u32},
    {0xffffffffu32, 0x00000001u32, 0x00000008u32, 0x0000001eu32, 0x00000027u32, 57u32},
    {0xffffffffu32, 0xffffffffu32, 0x00000009u32, 0x00000024u32, 0x0000002eu32, 57u32},
    {0xfffffffeu32, 0xffffffffu32, 0x0000000au32, 0x00000019u32, 0x00000034u32, 56u32},
    {0xdeadbeefu32, 0x00001234u32, 0xcafebabeu32, 0x119b4b47u32, 0xf6f7d846u32, 56u32},
    {0x000186a0u32, 0x80000001u32, 0xffffffffu32, 0x000c34fcu32, 0xfffe795bu32, 1u32},
    {0x12345678u32, 0x00009abcu32, 0x0f0f0f0fu32, 0x2e40a58fu32, 0x4b4b3cf9u32, 45u32},
    {0x80000000u32, 0xffffffffu32, 0x7fffffffu32, 0x3ffffffcu32, 0x6db6db6bu32, 47u32},
    {0xffffffffu32, 0x0000000au32, 0xffffffffu32, 0x199999b7u32, 0xfffffffcu32, 57u32},
    {0x3b9aca00u32, 0x000003e8u32, 0x0000000cu32, 0x000f4266u32, 0x000f427cu32, 1u32},
};
static const u64 wide_results[17] = {
    0x0000000000000000u64,
    0x0000000000010001u64,
    0x0000000000040002u64,
    0x00000000000a0003u64,
    0x00000000000e0004u64,
    0x0000000006e50005u64,
    0x00002aaa9c740006u64,
    0x00002aaa9c720007u64,
    0x0000ffff00000008u64,
    0x0000ffffffff0009u64,
    0x0000fffeffff000au64,
    0x0000000c490ababeu64,
    0x000006a0fffcffffu64,
    0x00000000aa1f0f0fu64,
    0x00000000ffffffffu64,
    0x00001999970bffffu64,
    0x0000000f4240000cu64,
};

[[noinline]] global u32 mixed(in u32 a, in u32 b, in u32 c) {
    return a / b + (a % b) * 7u32 + c * 3u32 + (u32)(((u64)a * (u64)c) >> 32u32);
}

[[noinline]] global i32 signed_mixed(in i32 a, in i32 b, in i32 c) {
    if (b == 0 || (a == (i32)0x80000000u32 && b == -1)) b = 7;
    return a / b - a % b + c * 5;
}

// The quotient's multiply-high starts each pass; the test compares the
// value it divides.
[[noinline]] global u32 digit_sum(in u32 value) {
    u32 sum = 0u32;
    do {
        sum = sum + value % 10u32;
        value = value / 10u32;
    } while (value != 0u32);
    return sum;
}

[[noinline]] global u64 wide(in u32 a, in u32 b, in u32 c) {
    const u64 x = (u64)a << 32u32 | (u64)c;
    const u64 y = (u64)b << 16u32 | 1u64;
    return x / y + x % y;
}

global u32 test_entry() {
    for (u32 k = 0u32; k < 17u32; ++k) {
        const u32 a = cases[k][0];
        const u32 b = cases[k][1];
        const u32 c = cases[k][2];
        if (mixed(a, b, c) != cases[k][3]) return 100u32 + k;
        if ((u32)signed_mixed((i32)a, (i32)b, (i32)c) != cases[k][4]) return 200u32 + k;
        if (digit_sum(a) != cases[k][5]) return 300u32 + k;
        if (wide(a, b, c) != wide_results[k]) return 400u32 + k;
    }
    return 0u32;
}
global u32 test_main() { return test_entry(); }
