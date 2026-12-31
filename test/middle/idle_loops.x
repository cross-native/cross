// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A loop without an effect whose results nothing reads goes, if it ends.
global volatile u32 level;
global u32 cells[64];

[[noinline, runtime_only]] global u32 counted(u32 n, u32 a) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i++) sum += cells[i & 63] * a;
    return a + 1;
}

[[noinline, runtime_only]] global u32 nested(u32 n, u32 a) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i++)
        for (u32 j = n; j != 0; j--)
            if (cells[(i + j) & 63] > a) sum += j;
    return a + 2;
}

// The copy of a word to itself is no store.
[[noinline, runtime_only]] global u32 copied(u32* p, u32 n) {
    for (u32 i = 0; i < n; i++) p[i] = p[i];
    return p[0];
}

// An odd step meets every value.
[[noinline, runtime_only]] global u32 threes(u32 from, u32 to) {
    for (u32 i = from; i != to; i += 3) ;
    return to;
}

// Signed counters and pointers do not wrap.
[[noinline, runtime_only]] global i32 passed(i32 from, i32 to) {
    for (i32 i = from; i <= to; i += 7) ;
    return to;
}

[[noinline, runtime_only]] global u32* walked(u32* from, u32* to) {
    for (u32* p = from; p < to; p += 2) ;
    return to;
}

// Each of these has a reason to stay.
[[noinline, runtime_only]] global u32 summed(u32 n, u32 off) {
    u32 sum = 0;
    for (u32 i = 0; i < n; i++) sum += cells[i + off];
    if (off < 60) sum ^= cells[off];
    return sum;
}

[[noinline, runtime_only]] global u32 found(u32 n, u32 key) {
    u32 i = 0;
    for (; i < n; i++) if (cells[i] == key) break;
    return i;
}

[[noinline, runtime_only]] global u32 last(u32 n) {
    u32 i = 0;
    for (; i < n; i += 5) ;
    return i;
}

[[noinline, runtime_only]] global u32 watched(u32 n) {
    for (u32 i = 0; i < n; i++) (void)level;
    return n;
}

[[noinline, runtime_only]] global u32 waited(u32 a) {
    u32 rounds = 0;
    while (level != a) rounds++;
    return a;
}

// Every value is at most the largest, and a step of two can pass the end.
[[noinline, runtime_only]] global u32 endless(u32 from) {
    for (u32 i = from; i <= 0xffffffff; i++) ;
    return from;
}

[[noinline, runtime_only]] global u32 twos(u32 from, u32 to) {
    for (u32 i = from; i != to; i += 2) ;
    return to;
}

[[noinline, runtime_only]] global u32 linked(u32 at) {
    while (at) at = cells[at & 63];
    return 3;
}

global i32 test_main() {
    for (u32 i = 0; i < 64; i++) cells[i] = i * 3;
    if (counted(100, 5) != 6 || nested(9, 7) != 9 || copied(&cells[1], 60) != 3) return 1;
    if (threes(1, 0) != 0 || passed(-20, 50) != 50 || walked(cells, cells + 63) != cells + 63) return 2;
    for (u32 i = 0; i < 64; i++) if (cells[i] != i * 3) return 3;
    // The limits decide how many of an unrolled loop's trips are left.
    for (u32 n = 0; n < 40; n++) {
        for (u32 off = 0; off < 24; off += 5) {
            u32 sum = 3 * (n * (n - 1) / 2 + n * off);
            if (summed(n, off) != (sum ^ off * 3)) return 4;
        }
        if (found(n, 30) != (n < 10 ? n : 10) || last(n) != (n + 4) / 5 * 5) return 5;
        if (watched(n) != n) return 6;
    }
    level = 4;
    if (waited(4) != 4 || twos(6, 40) != 40) return 7;
    cells[3] = 9;
    cells[9] = 0;
    if (linked(3) != 3) return 8;
    return 0;
}

global i32 test_entry() { return test_main(); }
