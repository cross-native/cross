// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 bias;
global volatile u32 row[8];

[[noinline, weak, clobber("s5")]] global u32 step(u32 value) -> "s5" {
    return (value + bias) ^ 9;
}

[[noinline]] static u32 relay(u32 value) {
    u32 a = row[0], b = row[1], c = row[2], d = row[3];
    u32 e = row[4], f = row[5], g = row[6], h = row[7];
    u32 result = step(value);
    return (result ^ a) * b + (result ^ c) * d +
           (result ^ e) * f + (result ^ g) * h + result + 13;
}

[[noinline]] global u32 caller_left(u32 value) {
    if (value < 64) return relay(value) ^ 3;
    return value;
}

[[noinline]] global u32 caller_right(u32 value) {
    if (value < 64) return relay(value + 2) ^ 7;
    return value;
}

[[noinline]] global u32 caller_both(u32 value) {
    if (value < 64) return relay(value) ^ relay(value + 5);
    return value;
}

[[noinline]] static u32 recursive(u32 depth, u32 value) {
    if (depth == 0) return relay(value);
    return recursive(depth - 1, value + depth) ^ depth;
}

global i32 test_entry() {
    bias = 5;
    if (caller_left(7) != 17 || caller_right(9) != 33) return 1;
    if (caller_both(4) != 25) return 2;
    if (recursive(3, 5) != 38) return 3;
    return caller_left(77) != 77 || caller_right(80) != 80 || caller_both(87) != 87;
}
