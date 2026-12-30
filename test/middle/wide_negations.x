// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Pairs of words taken from zero and from constants.
[[noinline]] global u64 negated(u64 x) { return -x; }
[[noinline]] global i64 magnitude(i64 x) { return x < 0 ? -x : x; }
[[noinline]] global u64 from_small(u64 x) { return 5 - x; }
[[noinline]] global u64 from_halves(u64 x) { return 0x500000007u64 - x; }
[[noinline]] global u64 from_large(u64 x) { return 0x123456789abcdefu64 - x; }

// The sum cancels only after its words became a pair.
static i16 step;
[[noinline]] global void set_step(i16 x) { step = x; }
[[noinline]] global u32 cancelled(u32 a, u32 c) {
    switch (c) {
    case 0: a -= step + (u64)a; break;
    case 5:
    }
    return a;
}

static const u64 inputs[] = {
    0, 1, 5, 7, 0xffffffffu64, 0x100000000u64, 0x500000007u64, 0x8000000000000000u64,
    0x7fffffffffffffffu64, 0x123456789abcdefu64, 0xfedcba9800000000u64, 0xffffffffffffffffu64,
};

global i32 test_entry() {
    for (u32 i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        const u64 x = inputs[i];
        if (negated(x) + x) return 1;
        if (from_small(x) + x != 5) return 2;
        if (from_halves(x) + x != 0x500000007u64) return 3;
        if (from_large(x) + x != 0x123456789abcdefu64) return 4;
        const u64 size = (u64)magnitude((i64)x);
        if (x >> 63 ? size + x != 0 : size != x) return 5;
    }
    set_step(11);
    if (cancelled(90, 0) != (u32)-11 || cancelled(90, 5) != 90 || cancelled(90, 7) != 90) return 6;
    set_step(-3);
    if (cancelled(0xfffffff0u32, 0) != 3) return 7;
    return 0;
}

global i32 test_main() { return test_entry(); }
