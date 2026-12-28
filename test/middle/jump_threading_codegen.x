// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "boolean_continuations.xh"
#include "threaded_scan.xh"

global u32 data[16];

// x < 10 bounds y to at most 27, so the second test is folded.
global u32 dominated(in u32 x, in const volatile u32 *limit) {
    if (x < 10u32) {
        const u32 y = x * 3u32;
        if (y > 30u32) return limit[1];
        return y;
    }
    return *limit;
}

[[noinline]] global u32 unexpected_relation(in u32 x) {
    data[0] = x;
    return x;
}

// Both orders are strict after composing a strict and a weak edge.
global u32 related(in u32 a, in u32 b, in u32 c) {
    if (a >= b) { data[1] = a; return b; }
    if (c < b) { data[1] = b; return c; }
    if (a >= c) return unexpected_relation(a);
    return a + c;
}

global u32 related_signed(in i32 a, in i32 b, in i32 c) {
    if (a <= b) { data[1] = (u32)a; return (u32)b; }
    if (c > b) { data[1] = (u32)b; return (u32)c; }
    if (c >= a) return unexpected_relation((u32)c);
    return (u32)a + (u32)c;
}

// Each arm's value of t decides the test after the join: each arm continues
// at its own return.
global u32 joined(in u32 c, in u32 a) {
    u32 t = 0u32;
    if (c != 0u32) t = 3u32; else t = (a & 7u32) | 8u32;
    if (t < 5u32) return t * 7u32 + a;
    return t * 11u32 + a;
}

[[noinline]] global u32 *step(in u32 x) { return x > 9u32 ? &data[x & 15u32] : (u32 *)0; }

// The null pointer that one edge passes decides the test after the join.
// That path continues at the return and forms no pointer.
global u32 found(in u32 x) {
    u32 *p = (u32 *)0;
    if (x > 3u32) p = step(x);
    if (p == (u32 *)0) return 7u32;
    return *p;
}

// With 64 or more live slots, a copy of the pick's computation continues
// past the test of the count and the reduction loop's first test.
global u32 release(in u32 live, in u32 seed, in u32 flags) {
    u32 result = 0u32;
    if (live < 64u32 && (flags & 3u32) != 0u32) {
        result = live * 3u32;
    } else if (live != 0u32) {
        u32 pick = (seed >> 8) & 63u32;
        while (pick >= live) pick = pick - live;
        result = pick * 1000u32 + live;
    }
    return result;
}

// Bypassing the test on the first arm's path copies the join's load and
// merges two values after it, which costs more than the presets allow.
global u32 loaded(in u32 i, in u32 flag) {
    u32 v = 0u32;
    const u32 index = i & 15u32;
    if (flag != 0u32) v = 5u32; else v = data[index];
    u32 w = data[(index + 1u32) & 15u32];
    if (v == 5u32) w = w + 1u32;
    data[index] = w;
    return w * 3u32 + v;
}

// Copying the decoder for every instruction of a large interpreter is
// outside the dispatch budget even with a cheap header.
[[noinline]] global u32 large_scan(const u8 *s, u32 *counts) {
    u32 state = 0;
    while (*s) {
        const u8 c = *s++;
        switch (state) {
        case 0: if (c & 1) { ++counts[0]; state = 1; } break;
        case 1: if (c & 2) { ++counts[1]; state = 2; } break;
        case 2: if (c & 4) { ++counts[2]; state = 3; } break;
        case 3: if (c & 8) { ++counts[3]; state = 4; } break;
        case 4: if (c & 16) { ++counts[4]; state = 5; } break;
        case 5: if (c & 32) { ++counts[5]; state = 6; } break;
        case 6: if (c & 64) { ++counts[6]; state = 7; } break;
        case 7: if (c & 128) { ++counts[7]; state = 8; } break;
        case 8: if (c & 3) { ++counts[8]; state = 0; } break;
        default: return 77;
        }
    }
    return state;
}
