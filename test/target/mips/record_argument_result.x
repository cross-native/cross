// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// An eabi32 call passes its record argument and its record result by
// address; the argument's last use is the call that defines the result, and
// the assembly callee reads the argument while it writes the result.
struct big { u32 v[16]; };

global volatile u32 seed;

[[abi("eabi32")]] global struct big reverse(in struct big source);

[[abi("eabi32"), noinline]] static struct big make(in u32 base) {
    struct big r;
    for (u32 i = 0; i < 16; ++i) r.v[i] = base * (i + 1) + i;
    return r;
}

global u32 test_entry() {
    struct big a = make(seed);
    struct big b = reverse(a);
    u32 wrong = 0;
    for (u32 i = 0; i < 16; ++i) {
        if (b.v[i] != seed * (16 - i) + 15) wrong = wrong + 1;
    }
    return wrong;
}
