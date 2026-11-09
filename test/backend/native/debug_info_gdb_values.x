// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 bump(in i32 v) {
    return v + 3;
}

[[noinline]] global i32 sum_to(in i32 count) {
    i32 total = 0;
    for (i32 i = 0; i < count; i += 1) {
        total += bump(i * 10);
    }
    return total;
}

// More values live across the call than the registers it preserves.
[[noinline]] global i32 crowd(in i32 seed) {
    i32 a = seed * 3;
    i32 b = seed * 5;
    i32 c = seed * 7;
    i32 d = seed * 11;
    i32 e = seed * 13;
    i32 f = seed * 17;
    i32 g = seed * 19;
    i32 h = seed * 23;
    i32 j = seed * 29;
    i32 k = seed * 31;
    i32 m = seed * 37;
    i32 n = seed * 41;
    i32 t = bump(seed + 1000);
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h ^ j ^ k ^ m ^ n ^ t;
}

global i32 entry(in i32 seed) {
    i32 first = bump(seed);
    i32 second = sum_to(first);
    i32 third = crowd(second);
    return third + second;
}
