// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 initial = 7;

[[noinline]] global u32 cycle(u32 n, u32 a) {
    u32 b = a + 1, c = a + 2, d = a + 3, e = a + 4;
    u32 f = a + 5, g = a + 6, h = a + 7, i = a + 8;
    while (n) {
        u32 temp = a;
        a = b; b = c; c = d; d = e; e = f; f = g; g = h; h = i; i = temp;
        --n;
    }
    return a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h + 9*i;
}

global i32 test_main() {
    return cycle(initial, initial) != 492;
}
