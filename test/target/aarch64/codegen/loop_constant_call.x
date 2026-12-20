// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
static u32 step(in u32 state, in u32 input) {
    return (state >> 9) ^ (input + state);
}

[[noinline, runtime_only]]
global u32 fold(in const u32 *data, in uptr count, in u32 state) {
    u32 sum = 0u32;
    for (uptr i = 0; i < count; ++i) {
        state = step(state, data[i]);
        sum = (sum + state) * 0x12000du32;
    }
    return sum;
}

// The cold call can clobber the adjusted base and the shift constant.
struct buffer {
    u8 padding[32768];
    u32 bits;
    u32 left;
};

static struct buffer store;

[[noinline, runtime_only]]
global u32 slow(in u32 i) {
    return i * 3u32;
}

[[noinline, runtime_only]]
global u32 consume(in volatile struct buffer *p, in u32 n) {
    u32 state = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 value = p->bits;
        if (value == i) value += slow(i);
        state += (value >> (24u32 - p->left)) + p->left;
        p->left += 1u32;
    }
    return state;
}

// The multiply runs more often than the call, but only on one arm.
[[noinline, runtime_only]]
global u32 rare(in const u32 *p, in u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 v = p[i];
        if (v != 0) sum += v * 91u32;
        else if (i > 1 && p[i - 1] == 0 && p[i - 2] == 0) sum += slow(i);
    }
    return sum;
}

global u32 test_main() {
    u32 data[3] = {17u32, 333u32, 2u32};
    if (fold(data, 0, 0x199u32) != 0u32) return 1u32;
    if (fold(data, 1, 0x199u32) != 502535586u32) return 2u32;
    if (fold(data, 3, 0x199u32) != 4081607577u32) return 3u32;
    store.bits = 2;
    store.left = 22;
    if (consume(&store, 0) != 0u32 || store.left != 22) return 4;
    if (consume(&store, 3) != 78u32 || store.left != 25) return 5;
    u32 runs[4] = {2, 0, 0, 0};
    if (rare(runs, 4) != 191u32) return 6;
    return 0u32;
}
