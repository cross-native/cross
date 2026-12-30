// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u32 count_steps(in u32 a, in u32 b, in u32 limit) {
    u32 sum = b;
    u32 state = a * 2654435761u32 + 151u32;
    u32 steps = 0u32;
    bool more = a != 0u32;
    while (more) {
        state = state * 1664525u32 + 1013904223u32; // Before increment
        u32 v = (state >> 13u32) & 255u32;
        sum = sum * 3u32 + v;
        steps = steps + 1u32;
        more = v > 124u32 || (sum & 7u32) >= 0u32;
        if (steps > limit)
            more = 1u32 == 0u32;
    }
    sum = sum ^ steps;
    sum = sum + 190u32;
    return sum;
}

[[noinline]]
global u32 keep_going(in u32 a, in u32 b, in u32 limit) {
    u32 sum = b;
    u32 state = a * 2654435761u32 + 149u32;
    u32 steps = 0u32;
    bool more = b > 132u32;
    while (more) {
        if (steps > limit)
            break;
        state = state * 1664525u32 + 1013904223u32;
        u32 v = (state >> 13u32) & 255u32;
        sum = sum * 3u32 + v;
        steps = steps + 1u32; // Before comparison
        more = v > 42u32 || (sum & 7u32) < 0u32;
    }
    sum = sum ^ steps;
    sum = sum + 172u32;
    return sum;
}

global void touch(in u32 v);

global u32 after_loop(in u32 a, in u32 b, in u32 c) {
    u64 A = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u64 B = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u32 t1 = ((a == 0x4u32) ? 0xffffc01fu32 : c);
    u32 t2 = (0x5u32 & 0xfu32);
    while (t2 != 0u32) {
        t1 = (0xcu32 | (t1 >> 25));
        t2 = t2 - 1u32;
    }
    u64 t3 = (((B != (0x0u64 - A)) ? (B + 0x1u64) : ((u64)a)) - ((((i64)((i8)((u64)b))) == ((i64)0x0u64)) ? 0x7u64 : B)); // After loop
    touch((((u32)t3) ^ t1));
    t3 = t3 + (B % (((u64)b) | 0x1u64));
    return t1 ^ (u32)(t3 ^ (t3 >> 32));
}

global u16 items[16];

global u32 rotated_index(u32 len, u32 count, u32 sum) {
    i32 limit = (i32)(len & 3) + 1;
    for (i32 outer = 1; outer < limit; ++outer) {
        i32 n = (i32)(count & 7);
        u16 value = items[0];
        for (i32 j = 0; j < 8; ++j) {
            if (j >= n) break;
            sum += value + j;
        }
        sum += items[outer];
    }
    return sum;
}
