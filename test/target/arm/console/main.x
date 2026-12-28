// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
struct Pair { u64 value; u32 tag; };
u32 blend(struct Pair p, f64 scale);
global u32 (*volatile forward)(struct Pair, f64) = blend;
global volatile u32 seed = 0x12345678u32;
global volatile f64 scale = 1.25;
global volatile u32 scratch[9];
[[section(EXTRA)]] global volatile u32 extra = 19;
[[section(ZERO)]] global volatile u32 empty;

[[noinline]] global u32 adjust(u32 x) {
    return (x ^ seed) + extra;
}

global u32 compute() {
    if (scratch[8] || empty) return 1;
    struct Pair a = { 0x123456789abcdef0u64 + seed, extra };
    scratch[8] = blend(a, scale);
    a.value = a.value + scratch[8];
    empty = forward(a, scale + 0.5);
    return scratch[8] ^ empty;
}
