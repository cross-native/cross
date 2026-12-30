// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A record of two halves and its first half can live in one register. Both
// must survive the calls that the later arguments make. test_entry returns
// zero when every result is right.

struct Pair { f32 x; f32 y; };
struct Words { u32 low; u32 high; };

global u32 calls;

[[noinline, runtime_only]]
global u32 record(u32 value) {
    ++calls;
    return value + calls;
}

static u32 mix(struct Pair p, u32 n) {
    u32 h = n * 29u32 + (u32)(i32)p.x;
    return h * 29u32 + (u32)(i32)p.y;
}

[[noinline, runtime_only]]
global u32 pairs(struct Pair p, u32 n) {
    u32 first = mix(p, record(n));
    u32 second = mix(p, record(first));
    return first * 31u32 + second;
}

static u32 join(struct Words w, u32 n) {
    u32 h = n * 29u32 + w.low;
    return h * 29u32 + w.high;
}

[[noinline, runtime_only]]
global u32 words(struct Words w, u32 n) {
    u32 first = join(w, record(n));
    u32 second = join(w, record(first));
    return first * 31u32 + second;
}

global i32 test_entry() {
    struct Pair p = {185.0f32, -102.0f32};
    struct Words w = {7u32, 11u32};
    if (pairs(p, 1u32) != 6062985u32) return 1;
    if (words(w, 1u32) != 3123594u32) return 2;
    return 0;
}

global i32 test_main() { return test_entry(); }
