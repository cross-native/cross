// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Frames above 128 bytes: the storage that many instructions name lies close
// to the stack pointer, whatever the order of the declarations.

[[noinline]] static void fill(in u8 *p) {
    for (u32 i = 0u32; i < 600u32; i++) p[i] = (u8)i;
}
[[noinline]] static u32 sum(in const u8 *p, in u32 n) {
    u32 total = 0u32;
    for (u32 i = 0u32; i < n; i++) total += (u32)p[i];
    return total;
}
[[noinline]] static void bump(in u32 *p, in u32 by) { *p += by; }
[[noinline]] static u32 mix(in u32 a, in u32 b) { return a * 31u32 + b; }

// Two scalars in the frame, declared after the array.
[[noinline]] global u32 locals(in u32 v) {
    u8 big[600];
    u32 count = v;
    u32 steps = 0u32;
    fill(big);
    bump(&count, 1u32);
    bump(&steps, 2u32);
    count += steps;
    bump(&count, steps);
    return sum(big, 600u32) + count * 3u32 + steps;
}

// More values across calls than the registers that calls preserve.
[[noinline]] global u32 spills(in u32 a, in u32 b, in u32 c, in u32 d, in u32 e, in u32 f) {
    u8 big[600];
    fill(big);
    const u32 g = mix(a, b), h = mix(c, d), i = mix(e, f), j = mix(b, c);
    const u32 k = mix(d, e), l = mix(f, a), m = mix(g, h), n = mix(i, j);
    u32 r = mix(k, l) ^ mix(m, n);
    r = mix(r, a) ^ g;
    r = mix(r, b) ^ h;
    r = mix(r, c) ^ i;
    r = mix(r, d) ^ j;
    r = mix(r, e) ^ k;
    r = mix(r, f) ^ l;
    return r + sum(big, 600u32) + m + n;
}

// A fixed frame above one page. Keep a value live across the calls
// so that the page steps start below a pushed register.
[[noinline]] global u32 pages(in u32 x) {
    u8 data[9000];
    fill(data);
    data[8999] = (u8)x;
    return x + sum(data, 600u32) + (u32)data[8999];
}

global i32 test_entry() {
    if (pages(5u32) != 69118u32) return 3;
    if (locals(5u32) != 69140u32) return 1;
    if (spills(1u32, 2u32, 3u32, 4u32, 5u32, 6u32) != 974989881u32) return 2;
    return 0;
}
