// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// A caller keeps values in the registers that a private callee does not
// write. Its frame writes some too: registers pushed for room, and the one
// that carries the return address where POP cannot load PC.

global volatile u32 cell;

[[noinline]] static u32 pass(const u32 *p) { return *p; }
[[noinline]] static u32 local(u32 v) { u32 words[2]; words[0] = v; words[1] = v; return pass(words); }
[[noinline]] global u32 around(u32 a, u32 b) {
    const u32 x = a * 3 + b;
    const u32 y = local(a);
    return x + b + y;
}

[[noinline]] static void touch() { cell = cell + 1; }
[[noinline]] static void relay() { touch(); touch(); }
[[noinline]] global u32 beside(u32 a, u32 b, u32 c, u32 d) {
    const u32 x = a ^ b, y = c - d;
    relay();
    return x * y + cell;
}
// A result of four words leaves no argument register for the link.
[[noinline]] global u128 quad(u128 x, u32 n) { relay(); return x + n; }

// More values than low registers.
[[noinline]] global u32 pressed(const u32 *a, const u32 *b, const u32 *c, u32 n) {
    u32 s = 0, t = 1, u = 2;
    for (u32 i = 0; i < n; i += 4) {
        s += a[i] * b[i];
        t ^= b[i] + c[i];
        u += a[i] ^ c[i];
    }
    return s ^ t ^ u;
}

[[noinline]] global u32 total(const u32 *a, i32 n) {
    u32 s = 0;
    for (i32 i = 0; i < n; ++i) s += a[i];
    return s;
}
[[noinline]] global void fill(u32 *a, u32 n, u32 v) { while (n--) *a++ = v; }

static u32 words[12];

global i32 test_main() {
    if (around(5, 9) != 38) return 1;
    cell = 7;
    if (beside(12, 10, 9, 4) != 39) return 2;
    if (quad(0xffffffffffffffffffffffffu128, 1) != 0x1000000000000000000000000u128 || cell != 11) return 3;
    fill(words, 12, 3);
    if (total(words, 12) != 36 || total(words, 0) != 0 || total(words, -1) != 0) return 4;
    for (u32 i = 0; i < 12; ++i) words[i] = i + 1;
    if (pressed(words, words + 2, words + 1, 8) != 39) return 5;
    return 0;
}
