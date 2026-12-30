// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Block { u32 words[7]; };

global volatile u32 sink;

[[noinline, runtime_only]] global u32 step(u32 a, u32 b) {
    sink = a;
    return a * 3 + b;
}

// More arguments live across calls than any target has registers for.
[[noinline, runtime_only]] global u32 many(
    u32 a0, u32 a1, u32 a2, u32 a3, u32 a4, u32 a5, u32 a6, u32 a7, u32 a8, u32 a9, u32 a10, u32 a11, u32 a12,
    u32 a13, u32 a14, u32 a15, u32 a16, u32 a17, u32 a18, u32 a19, u32 a20, u32 a21, u32 a22, u32 a23, u32 a24,
    u32 a25, u32 a26, u32 a27, u32 a28, u32 a29, u32 a30, u32 a31, u32 a32, u32 a33, u32 a34, u32 a35) {
    u32 s = step(a0 + a1 + a2 + a3, a4 + a5 + a6 + a7);
    s = step(s, a8) ^ a35;
    s = step(s, a9) ^ a34;
    s = step(s, a10) ^ a33;
    s = step(s, a11) ^ a32;
    s = step(s, a12) ^ a31;
    s = step(s, a13) ^ a30;
    s = step(s, a14) ^ a29;
    s = step(s, a15) ^ a28;
    s = step(s, a16) ^ a27;
    s = step(s, a17) ^ a26;
    s = step(s, a18) ^ a25;
    s = step(s, a19) ^ a24;
    s = step(s, a20) ^ a23;
    return step(s, a21) ^ a22;
}

// Only the first and the last one are read.
[[noinline, runtime_only]] global u32 skipped(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j,
                                              u32 k, u32 l) {
    return a - l;
}

[[noinline, runtime_only]] global u32 last(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j,
                                           u32 k, u32 l) {
    return ((((((((((a * 3 + b) * 3 + c) * 3 + d) * 3 + e) * 3 + f) * 3 + g) * 3 + h) * 3 + i) * 3 + j) * 3 + k) * 3 + l;
}

// The final call takes the arguments in another order, in the same slots.
[[noinline, runtime_only]] global u32 turned(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, u32 i, u32 j,
                                             u32 k, u32 l) {
    u32 s = step(a, l);
    s = step(s, k);
    s = step(s, j) + i;
    sink = s;
    return last(s, l, k, j, i, h, g, f, e, d, c, b);
}

[[noinline, runtime_only]] global void change(struct Block *block, u32 *word) {
    for (u32 n = 0; n < 7; n++) block->words[n] += *word;
    *word = 1000;
}

// Memory that an argument's address reaches is not the argument's value.
[[noinline, runtime_only]] global u32 reached(u32 a, u32 b, u32 c, u32 d, struct Block block, u32 word, u32 after) {
    u32 before = block.words[0] + block.words[6] + word;
    u32 kept = step(a, b) + step(c, d);
    change(&block, &word);
    kept = step(kept, before) + step(before, after);
    return kept + block.words[0] * 5 + block.words[6] * 7 + word * 11 + after;
}

// Narrow, wide and floating arguments, read in and around a loop.
[[noinline, runtime_only]] global u64 kinds(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g, u32 h, i8 i, u8 j, i16 k,
                                            u16 l, i64 m, u64 n, f64 o, f32 p, f64 q, f32 r, f64 s, f64 t, f64 u,
                                            f64 v, f64 w, f64 x, u32 rounds) {
    u64 sum = a + b + c + d;
    for (u32 round = 0; round < rounds; round++) {
        sum = sum * 3 + (u64)(i64)i + j + (u64)(i64)k + l + (u64)m + n;
        sum += step((u32)sum, e) + step(f, g) + h;
        sum += (u32)(i32)(o + p + q + r) + (u32)(i32)(s + t + u + v + w + x);
    }
    return sum + (u64)(i64)i + (u64)(i64)k;
}

global u32 table[16];

// An argument that nothing reads can share its home with one that arrives
// later on the stack.
[[noinline, runtime_only]] global u32 unread(u32 a, u32 b, u32 c, u32 *d, u32 *e, u32 *f, u32 g, u64 h, u32 i, u64 j) {
    u32 sum = a * 31 + b;
    sum = (sum * 31 + c) * 31 + g;
    sum = sum * 31 + (u32)h + (u32)(h >> 32);
    sum = sum * 31 + i;
    sum = sum * 31 + (u32)j + (u32)(j >> 32);
    const u32 last = table[13] & 15;
    stack u64 cells[last + 4];
    for (u32 n = 0; n <= last; n++) cells[n] = (u64)(n * 7 + sum);
    sum = (sum ^ a) * 31 + b;
    table[table[1] & 15] ^= b;
    for (u32 n = 0; n <= last; n++) sum = sum * 5 + (u32)cells[n];
    return sum;
}

global i32 test_main() {
    const u32 v = many(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26,
                       27, 28, 29, 30, 31, 32, 33, 34, 35, 36);
    u32 s = 10 * 3 + 26;
    for (u32 n = 0; n < 14; n++) s = (s * 3 + 9 + n) ^ (36 - n);
    if (v != s) return 1;
    if (skipped(40, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12) != 28) return 7;
    u32 t = ((1 * 3 + 12) * 3 + 11) * 3 + 10 + 9;
    const u32 rest[11] = {12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2};
    for (u32 n = 0; n < 11; n++) t = t * 3 + rest[n];
    if (turned(1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12) != t) return 2;
    struct Block block = { .words = {10, 20, 30, 40, 50, 60, 70} };
    const u32 before = 10 + 70 + 9;
    const u32 kept = (1 * 3 + 2) + (3 * 3 + 4);
    if (reached(1, 2, 3, 4, block, 9, 8) !=
        kept * 3 + before + before * 3 + 8 + 19 * 5 + 79 * 7 + 1000 * 11 + 8) return 3;
    if (block.words[0] != 10) return 4;
    u64 sum = 10;
    for (u32 n = 0; n < 3; n++) {
        sum = sum * 3 - 9 + 250 - 300 + 65000 - 5000000000 + 7000000000;
        sum += (u32)((u32)sum * 3 + 5) + (6 * 3 + 7) + 8;
        sum += (1 + 2 + 3 + 4) + (5 + 6 + 7 + 8 + 9 + 10);
    }
    if (kinds(1, 2, 3, 4, 5, 6, 7, 8, -9, 250, -300, 65000, -5000000000, 7000000000, 1.0, 2.0f32, 3.0, 4.0f32, 5.0,
              6.0, 7.0, 8.0, 9.0, 10.0, 3) != sum - 9 - 300) return 5;
    u32 w = ((1 * 31 + 8) * 31 + 15) * 31 + 43;
    w = ((w * 31 + 60) * 31 + 57) * 31 + 72;
    const u32 first = w;
    w = (w ^ 1) * 31 + 8;
    for (u32 n = 0; n < 3; n++) w = w * 5 + n * 7 + first;
    table[13] = 2;
    u32 *other = &table[2];
    if (unread(1, 8, 15, other, other, other, 43, 42949673010, 57, 51539607612) != w) return 6;
    return 0;
}

global i32 test_entry() { return test_main(); }
