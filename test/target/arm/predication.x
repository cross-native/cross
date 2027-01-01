// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 clip(i32 x, i32 lo, i32 hi) {
    if (x < lo) x = lo;
    if (x > hi) x = hi;
    return x;
}

[[noinline]] global u32 adjust(u32 x, u32 n) {
    if (n == 5) x += 23;
    return x;
}

[[noinline]] global u32 probe(u32 a, u32 b, u32 *p) {
    if (a == 0 || b == 7) return a;
    return *p;
}

[[noinline]] global void guarded(u32 x, u32 *a) {
    if (x == 2) *a = x;
}

[[noinline]] global u64 pick(u64 a, u64 b, u32 flag) {
    return flag ? a : b;
}

[[noinline]] global u32 skip(u32 x, u32 *p) {
    if (!x) return 0;
    return p[0] + p[1] + p[2] + p[3] + p[4] + p[5];
}

[[noinline]] global void both(u32 x, u32 y, u32 *p) {
    if (x != 5 && y != 9) *p = x;
}

[[noinline]] global void fill(u32 x, u32 *p) {
    if (x) {
        p[0] = x;
        p[2] = x;
        p[4] = x;
        p[6] = x;
    }
}

global u32 data[7] = {3, 1, 4, 1, 5, 9};
global volatile u32 seed = 5;

[[noinline]] global u32 steps(u64 x, u64 y, i32 n, i32 m) {
    u32 bits = 0;
    if (!y) return 0;
    for (; n > m; --n) {
        u64 d = x - y;
        if (d >> 63 == 0) {
            x = d;
            ++bits;
        }
        bits <<= 1;
        x <<= 1;
    }
    u64 d = x - y;
    if (d >> 63 == 0) {
        x = d;
        ++bits;
    }
    return bits ^ (u32)x ^ (u32)(x >> 32);
}

[[noinline]] global u32 stitch(u32 *next, u32 *order, i32 n) {
    u32 first = 0, last = 0;
    while (n > 0) {
        u32 item = *order++;
        if (last) next[last] = item;
        else first = item;
        last = item;
        n--;
    }
    return first;
}

global i32 test_main() {
    if (steps(0x123456789u64, 0xabcdef129u64, 32, 0) != 0xdd4f5737u32) return 8;
    u32 next[5] = {0};
    if (stitch(next, data, 3) != 3 || next[3] != 1 || next[1] != 4) return 9;
    u32 x = seed;
    if (clip(-12, -4, 4) != -4 || clip(17, -4, 4) != 4 || clip(1, -4, 4) != 1) return 1;
    if (adjust(9, x) != 32 || adjust(7, 6) != 7) return 2;
    if (probe(0, x, 0) || probe(x, 7, 0) != 5 || probe(x, 2, data) != 3) return 3;
    if (skip(0, 0) || skip(1, data) != 23) return 4;
    guarded(3, 0);
    guarded(2, data);
    if (data[0] != 2) return 5;
    both(x, 0, 0);
    both(4, 9, 0);
    both(7, 0, data);
    if (data[0] != 7) return 6;
    fill(0, 0);
    fill(x, data);
    if (data[0] != 5 || data[2] != 5 || data[4] != 5 || data[6] != 5) return 7;
    u64 a = 0x1111222233334444u64;
    u64 b = 0xffff000012345678u64;
    return pick(a, b, x) != a || pick(a, b, 0) != b;
}
