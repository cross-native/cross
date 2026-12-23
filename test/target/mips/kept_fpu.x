// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Handlers under an ABI whose calls keep every floating register: they save
// what the functions they call may change, and nothing where none of those
// uses the FPU.
static u32 events;
static f32 level = 1.5f32;

[[noinline]] static void count(in u32 n) { events += n; }
[[noinline]] static void blend(in u32 n) { level = level * 0.5f32 + (f32)n; }

[[noinline, abi("kept_fpu")]] global void plain_handler(in u32 n) {
    count(n);
    count(n + 1u32);
}
[[noinline, abi("kept_fpu")]] global void float_handler(in u32 n) {
    count(n);
    blend(n);
}

// Its values may stay in registers that an ordinary call would change.
[[noinline]] global f32 interrupted(in f32 a, in f32 b, in f32 c, in u32 n) {
    const f32 x = a * b, y = b + c, z = a - c;
    plain_handler(n);
    float_handler(n);
    return x * y - z;
}

global i32 test_entry() {
    if (interrupted(2.0f32, 3.0f32, 4.0f32, 5u32) != 44.0f32) return 1;
    if (events != 16u32 || level != 5.75f32) return 2;
    if (interrupted(-1.0f32, 0.5f32, 2.0f32, 6u32) != 1.75f32) return 3;
    if (events != 35u32 || level != 8.875f32) return 4;
    return 0;
}
