// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Nothing reaches the first part of `pick`. Without the cleanup of the control
// flow it stays in the function, and its values must not take part in register
// allocation: no path from the entry defines them.

static u32 mem[16];

[[noinline]] static u32 slow(u32 x, u32 y) { mem[y & 15] += x; return (x * 7 + y) & 3 ? 0 : 1; }
static u32 quick(u32 x, u32 y) { if ((x ^ y) & 4) return slow(x, y); return 0; }
static i32 grade(u32 x) { if (x > 0x80000000) return -1; if ((x & 7) == 3) return 1; return 0; }

[[abi("aapcs"), noinline]] global u32 pick(u32 a, u32 b, u32 c) {
    u32 v0 = 0, v1 = 0, v2 = 5, v3 = b;
    i32 f0 = 0;
    switch (a & 3) { case 0: goto last; case 1: goto last; case 2: goto last; default: goto middle; }
first:
    if ((v0 & 3) == 2) { v1 += b; f0 = grade(v2); } else { v1 -= (v1 & (v3 * a)); f0 = 0; }
    v3 -= ((v3 | a) * (c - v0));
    if ((v1 & 2) == 2) { f0 = 0; } else { f0 = grade(v3); }
    if (f0 > 0) { f0 = (i32)quick(v0, v1); f0 = 1; } else { f0 = (i32)slow(v1, v0); }
middle:
    if ((v0 & 2) == 2) { f0 = 0; } else { f0 = (i32)quick(v0, v3); }
last:
    return v3;
}

global i32 test_main() {
    if (pick(0, 9, 1) != 9 || pick(3, 4, 1) != 4 || pick(3, 21, 1) != 21) return 1;
    return mem[4] != 0 || mem[5] != 0;
}
