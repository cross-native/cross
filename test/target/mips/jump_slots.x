// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[64];
global u32 touches;

[[noinline, weak, runtime_only]]
global u32 fetch(u32 *p) { return *p + 13u32; }

[[noinline, weak, runtime_only]]
global void touch() { ++touches; }

[[noinline]]
global u32 pair(u32 *p) {
    u32 held = fetch(p);
    touch();
    return held;
}

[[noinline]]
global u32 address() { return fetch(table) + 9u32; }

// Several exits share the restores. Only the first exit needs no result move.
[[noinline]]
global u32 shared(u32 *p, u32 n) {
    u32 a = fetch(p);
    u32 b = fetch(p + 1);
    u32 c = fetch(p + 2);
    u32 d = fetch(p + 3);
    u32 e = fetch(p + 4);
    u32 f = fetch(p + 5);
    if (n == 1) return f;
    if (n == 2) { touch(); return 0; }
    if (n == 3) return c + d;
    if (n == 4) return e;
    return a + b + c + d + e + f;
}

[[noinline]]
global u32 step(u32 n, u32 *p) {
    while (n > 1) {
        if (*p == 2) goto finish;
        --n;
        ++p;
    }
    if (*p == 1) return 3;
finish:
    return n + 9u32;
}

[[noinline]]
global u32 chain(u32 n, u32 *p) {
    if (n == 0) goto finish;
    if (n == 1) { touch(); goto finish; }
    if (n == 3) { touch(); touch(); goto finish; }
    if (n == 2) { touch(); return 4; }
finish:
    return *p;
}

[[noinline]]
global u32 combine(u32 n, u32 *p) {
    if (n == 0) goto finish;
    if (n == 1) { touch(); goto finish; }
    if (n == 3) { touch(); touch(); goto finish; }
    if (n == 2) { touch(); return 4; }
finish:
    return n + 0x12345678u32;
}

[[noinline, weak, runtime_only]]
global u32 put(u32 x, u32 y) { return x + y; }

// Fallthrough still needs the argument move. Two jumps and the
// final conditional edge may issue it before resuming at the call.
[[noinline]]
global u32 copied(u32 n, u32 m) {
    if (n == 0) goto finish;
    if (n == 1) { touch(); goto finish; }
    if (n == 3) { touch(); touch(); goto finish; }
    if (n == 2) { touch(); return 4; }
finish:
    return put(n, m) + 7u32;
}

// The second stack word must survive stores on every path.
[[noinline]]
global u32 spill(u32 n) {
    u32 box[2];
    box[1] = 54321u32;
    if (n == 0) goto finish;
    if (n == 1) { touch(); goto finish; }
    if (n == 3) { touch(); touch(); goto finish; }
    if (n == 2) { touch(); return 4; }
finish:
    box[0] = n;
    return fetch(box) + box[1];
}

// An extra high relocation after the matching low cannot be linked.
[[noinline]]
global u32 symbolic(u32 n) {
    if (n == 0) goto finish;
    if (n == 1) { touch(); goto finish; }
    if (n == 3) { touch(); touch(); goto finish; }
    if (n == 2) { touch(); return 4; }
finish:
    return fetch(table) + n;
}

global u32 test_entry() {
    u32 cells[8] = {0x37bad12au32, 5, 2, 1, 13, 17, 23, 0xfedc3210u32};
    u32 *p = cells + 1;
    table[0] = 29;
    table[1] = 0xabcdu32;
    if (pair(p) != 18 || address() != 51 || touches != 1) return 1;
    if (shared(p, 1) != 36 || shared(p, 2) != 0 || shared(p, 3) != 40 ||
        shared(p, 4) != 30 || shared(p, 5) != 139 || touches != 2) return 2;
    if (step(4, p) != 12 || step(2, p + 2) != 10 || step(1, p + 2) != 3) return 3;
    for (u32 n = 0; n < 5; ++n) {
        if (chain(n, p) != (n == 2 ? 4u32 : 5u32)) return 4;
        if (combine(n, p) != (n == 2 ? 4u32 : n + 0x12345678u32)) return 5;
        if (copied(n, 53) != (n == 2 ? 4u32 : n + 60u32)) return 6;
        if (spill(n) != (n == 2 ? 4u32 : n + 54334u32)) return 7;
        if (symbolic(n) != (n == 2 ? 4u32 : n + 42u32)) return 8;
    }
    if (touches != 22 || fetch(table + 1) != 0xabdau32 ||
        fetch(cells) != 0x37bad137u32 || fetch(cells + 7) != 0xfedc321du32) return 9;
    return 0;
}
