// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 level;
global u16 cells[32];

// Nothing reads `kept`, so no test is left.
[[noinline, runtime_only]] global u32 either(u32 a, u32 b) {
    u32 kept = 0;
    if ((a & 2) || b > 7) kept = 1;
    else kept = 2;
    return a + b;
}

[[noinline, runtime_only]] global u32 nested(u32 a, u32 b, u32 c) {
    u32 kept = 0;
    if (a > b && ((b & 1) || c > 9 || a == c)) {
        if (c & 4) kept = b;
    } else if (c < 3) {
        kept = a;
    }
    return a + b;
}

[[noinline, runtime_only]] global void filled(u32 count, i32 limit) {
    for (u32 n = 1; n < count; n += 3) {
        u32 kept;
        if ((n & 2) || limit > 7) kept = 1;
        else kept = 2;
        cells[n & 31] = 5;
    }
}

// The volatile read stays without its test.
[[noinline, runtime_only]] global u32 watched(u32 a, u32 b) {
    u32 kept = 0;
    if (level > 3 && a > 5) kept = 1;
    return a + b;
}

// Here the ends meet in front of a value that tells them apart.
[[noinline, runtime_only]] global u32 chosen(u32 a, u32 b) {
    u32 result = 20;
    if ((a & 2) || b > 7) result = a * 3;
    return result;
}

// One end leads back into the loop and the other leaves it.
[[noinline, runtime_only]] global u32 waited(u32 a) {
    u32 rounds = 0;
    while (level != a) rounds++;
    return rounds;
}

global i32 test_main() {
    level = 4;
    if (either(3, 4) != 7 || nested(9, 8, 7) != 17 || nested(1, 2, 3) != 3) return 1;
    filled(20, 3);
    u32 sum = 0;
    for (u32 n = 0; n < 32; n++) sum += cells[n];
    if (sum != 35) return 2;
    if (watched(6, 7) != 13 || waited(4) != 0) return 3;
    if (chosen(2, 0) != 6 || chosen(5, 8) != 15 || chosen(5, 7) != 20) return 4;
    return 0;
}

global i32 test_entry() { return test_main(); }
