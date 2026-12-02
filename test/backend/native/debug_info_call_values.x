// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 seed;
global volatile u32 escaped;
global u32 sample(in u32 input, in u32 control);

[[noinline, runtime_only]] global u32 exercise(in u32 control) {
    u32 base = seed;
    u32 other = seed + 11u32;
    i32 literal = -1234i32;
    u32 tick = sample((base ^ other) + 23u32, control);
    escaped = base + other + tick;
    return escaped;
}

[[noinline, runtime_only]] global u32 exercise_spill(in u32 control) {
    u32 base = seed;
    u32 other = seed + 19u32;
    u32 tick = sample((base * other) - 3u32, control);
    escaped = base + other + tick;
    return escaped;
}
