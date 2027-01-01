// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[5] = {1, 2, 5, 6, 7};

[[noinline]] u32 work(u32 x, u32 y) {
    volatile u8 a[8193];
    a[x] = 33;
    a[8192] = 11;
    return a[x] + table[y] + x * 3 + a[8192];
}

global i32 test_main() {
    return work(12, 2) != 85;
}
