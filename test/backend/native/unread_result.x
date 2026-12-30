// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// No caller reads the result of fill, so what it returns is undefined, and an
// undefined value needs no register across the dynamic array.

global volatile u32 source = 5, sink;

[[noinline]] static u64 fill(u32 n) {
    u8 bytes[n + 2];
    for (u32 i = 0; i < n; ++i) bytes[i] = (u8)i;
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) sum = sum * 3u32 + bytes[i];
    sink = sum;
    return (u64)(sum ^ 2u32);
}

global i32 test_entry() {
    fill(source);
    return sink != 58u32;
}

global i32 test_main() { return test_entry(); }
