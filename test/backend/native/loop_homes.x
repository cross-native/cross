// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A loop that carries more values than a processor has registers, where each
// path changes one of them. test_entry returns zero when every result matches
// values computed independently; loop_homes.py counts what the paths move.

#define VALUES(X) \
    X(0, 1, 7) X(1, 2, 18) X(2, 3, 29) X(3, 4, 10) X(4, 5, 21) X(5, 6, 2) \
    X(6, 7, 13) X(7, 8, 24) X(8, 9, 5) X(9, 10, 16) X(10, 11, 27) X(11, 12, 8) \
    X(12, 13, 19) X(13, 14, 0) X(14, 15, 11) X(15, 16, 22) X(16, 17, 3) X(17, 18, 14) \
    X(18, 19, 25) X(19, 20, 6) X(20, 21, 17) X(21, 22, 28) X(22, 23, 9) X(23, 24, 20) \
    X(24, 25, 1) X(25, 26, 12) X(26, 27, 23) X(27, 28, 4) X(28, 29, 15) X(29, 0, 26)

#define START(n, a, b) u32 v##n = seed[n];
#define STEP(n, a, b) case n: v##n = (v##n ^ v##a) + v##b + word; break;
#define STORE(n, a, b) seed[n] = v##n;

[[noinline, runtime_only]]
global u32 run(const u8 *code, u32 count, u32 *seed) {
    VALUES(START)
    u32 word = 1u32;
    for (u32 i = 0; i < count; ++i) {
        word = word * 5u32 + 3u32;
        switch (code[i]) {
            VALUES(STEP)
            default: word ^= 9u32; break;
        }
    }
    VALUES(STORE)
    return word;
}

#define FLOAT_START(n, a, b) f32 v##n = seed[n];
#define FLOAT_STEP(n, a, b) case n: v##n = (v##n - v##a) + v##b; break;

// The same with floating values.
[[noinline, runtime_only]]
global u32 run_floating(const u8 *code, u32 count, f32 *seed) {
    VALUES(FLOAT_START)
    u32 others = 0u32;
    for (u32 i = 0; i < count; ++i) {
        switch (code[i]) {
            VALUES(FLOAT_STEP)
            default: ++others; break;
        }
    }
    VALUES(STORE)
    return others;
}

global u8 code[240];
global u32 words[30];
global f32 reals[30];

global i32 test_entry() {
    for (u32 i = 0; i < 240u32; ++i) code[i] = (u8)((i * 37u32 + (i >> 3u32)) & 31u32);
    for (u32 i = 0; i < 30u32; ++i) {
        words[i] = i * 2654435761u32;
        reals[i] = (f32)(i32)(i & 7u32);
    }
    u32 word = run(code, 240u32, words);
    u32 sum = 0u32;
    for (u32 i = 0; i < 30u32; ++i) sum = sum * 31u32 + words[i];
    u32 others = run_floating(code, 240u32, reals);
    u32 total = 0u32;
    for (u32 i = 0; i < 30u32; ++i) total = total * 3u32 + (u32)(i32)reals[i];
    if (word != 175198333u32) return 1;
    if (sum != 2550529309u32) return 2;
    if (others != 16u32) return 3;
    if (total != 261215183u32) return 4;
    return 0;
}

global i32 test_main() { return test_entry(); }
