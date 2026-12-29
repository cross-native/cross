// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A private call that returns f64 in d0 writes both s0 and s1, even where
// nothing reads the result. The loop's constants wait in other registers.
static u32 total;

[[noinline, runtime_only]] static u32 add(i64 step, u32 weight, f32 value) {
    total += (u32)step * weight + (u32)(i32)value;
    return total;
}

[[noinline, runtime_only]] static f64 twice(u32 a, u32 b, f64 x) {
    total ^= a + b;
    return x + x;
}

[[noinline]] global u32 mix(u32 rounds) {
    u32 last = 0;
    for (u32 i = 0; i < rounds; ++i) {
        last += add(3, i, 7.0f32);
        last ^= add(5, last & 3, 123.0f32);
        last += add(1, 2, 276.0f32);
        twice(last & 15, i, 1.5);
    }
    return last;
}

global i32 test_main() {
    return mix(4) != 5852u32;
}
