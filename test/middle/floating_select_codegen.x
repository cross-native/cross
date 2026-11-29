// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 distance(in f32 a, in f32 b) {
    return a > b ? a - b : b - a;
}

[[noinline]] global f64 wrap64(in f64 x) {
    return x >= 360.0 ? x - 360.0 : x;
}

[[noinline]] global f32 pick_ne(in f32 a, in f32 b, in f32 x, in f32 y) {
    return a != b ? x : y;
}

[[noinline]] global f32 pick_sign(in i32 i, in f32 x, in f32 y) {
    return i < 0 ? x : y;
}

// Two constants on an integer condition select their bit patterns.
[[noinline]] global f32 offset(in u64 n, in f32 x) {
    return x + ((n & 2u64) != 0u64 ? 0.75f32 : -0.5f32);
}

[[noinline]] global f64 offset64(in u64 n, in f64 x) {
    return x + ((n & 2u64) != 0u64 ? 0.75 : -0.5);
}

[[noinline]] global f64 pick_sign64(in bool b) {
    return b ? -1.25 : 1.25;
}
