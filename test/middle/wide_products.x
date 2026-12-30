// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 scale(u64 x) { return x * (1u64 << 25); }
[[noinline]] global u64 scale_top(u64 x) { return 0x8000000000000000u64 * x; }
[[noinline]] global i64 signed_scale(i64 x) { return (1i64 << 33) * x; }
[[noinline]] global u64 times_three(u64 x) { return x * 3u64; }

static u64 turn(u64 x, u64 n) { return (x >> n) ^ (x << (64 - n)); }

// Enough calls to exceed the ordinary per-caller expansion allowance.
#define STEP(x) x = turn(x, 7); x = turn(x, 9); x = turn(x, 17); x = turn(x, 31)
#define FOUR(x) STEP(x); STEP(x); STEP(x); STEP(x)
[[noinline]] global u64 cascade(u64 x) {
    FOUR(x); FOUR(x); FOUR(x); FOUR(x); STEP(x);
    return x;
}

global i32 test_entry() {
    const u64 x = 0x87654321f0e1d2c3u64;
    if (scale(x) != 0x43e1c3a586000000u64) return 1;
    if (scale_top(x) != 0x8000000000000000u64 || scale_top(x + 1) != 0) return 2;
    if (signed_scale(-7) != -60129542144i64) return 3;
    if (times_three(x) != x + x + x) return 4;
    if (cascade(x) != x) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
