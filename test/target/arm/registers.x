// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 sample = 12;
[[noinline]] global u32 increment(u32 x) { return x + 3; }
[[noinline]] global u32 nested(u32 x, u32 y, u32 z, u32 w) {
    sample = w;
    return increment(x * y + z) + w;
}

// BL replaces the caller's value of LR before nested saves its own link.
[[noinline]] global u32 caller() {
    u32 save = sample;
    return nested(2, 3, 5, 7) ^ save;
}
[[noinline]] global u32 mix(u32 a, u32 b, u32 c, u32 d) {
    return nested(a * b + c, b * c + d, c * d + a, d * a + b) + 1;
}

[[noinline]] global u32 far(u32 a, u32 b, u32 c, u32 d) {
    volatile u32 words[4001];
    words[4000] = a + b + c + d;
    return mix(a, b, c, d) + words[4000];
}

global i32 test_main() {
    if (caller() != (21 ^ 12)) return 1;
    if (mix(2, 3, 5, 7) != 300) return 2;
    if (far(2, 3, 5, 7) != 317) return 3;
    return 0;
}
