// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 significant(u32 x) {
    u32 n = 0;
    while (x) {
        x >>= 1;
        ++n;
    }
    return n;
}

[[noinline, runtime_only]]
global u64 wide(u64 x, u64 n) {
    while (x >>= 1) ++n;
    return n;
}

[[noinline, runtime_only]]
global u8 leading(u8 x, u8 n) {
    while (x) {
        x >>= 1;
        ++n;
    }
    return n;
}

[[noinline, runtime_only]]
global u32 left(u16 x) {
    u32 n = 1;
    while (x <<= 1) ++n;
    return n;
}

[[noinline, runtime_only]]
global u32 trailing(u64 x) {
    u32 n = 0;
    while (x) {
        x <<= 1;
        ++n;
    }
    return n;
}

[[noinline, runtime_only]]
global u16 signed_steps(i32 x) {
    u16 n = 1;
    while (x >>= 1) ++n;
    return n;
}

[[noinline, runtime_only]]
global u32 narrow(i8 x) {
    u32 n = 0;
    while (x) {
        ++n;
        x >>= 1;
    }
    return n;
}

[[noinline, runtime_only]]
global u32 magnitude(i64 x) {
    if (x < 0) x = -x;
    u32 n = 0;
    while (x) {
        ++n;
        x >>= 1;
    }
    return n;
}

[[noinline, runtime_only]]
global u16 memory(i32 x, u16 *cell) {
    i32 v = x < 0 ? -x : x;
    *cell = 1;
    while (v >>= 1) ++*cell;
    return *cell;
}

[[noinline, runtime_only]]
global u32 observed(u32 x, volatile u32 *p) {
    u32 n = 0;
    while (x >>= 1) {
        *p = x;
        ++n;
    }
    return n;
}

[[noinline, runtime_only]]
global u32 also_live(u32 x) {
    u32 n = 0;
    while (x >>= 1) ++n;
    return n + x;
}

global u32 test_entry() {
    if (significant(0) != 0 || significant(1) != 1 || significant(0x80000000u32) != 32) return 1;
    if (wide(0, 4) != 4 || wide(1, 7) != 7 || wide(8, 2) != 5 ||
        wide(0x8000000000000000u64, 1) != 64) return 2;
    if (left(0) != 1 || left(1) != 16 || left(0x8000) != 1 || left(40) != 13) return 3;
    if (trailing(0) != 0 || trailing(1) != 64 || trailing(0x8000000000000000u64) != 1 ||
        trailing(0xf00000000u64) != 32) return 4;
    if (signed_steps(0) != 1 || signed_steps(1) != 1 || signed_steps(2147483647) != 31 ||
        magnitude(-1) != 1 || magnitude(-0x4000000000000000i64) != 63) return 5;
    for (u32 i = 0; i < 256; ++i) {
        u32 n = 0;
        for (u32 k = 1; k <= i; k *= 2) ++n;
        if (leading((u8)i, 253) != (u8)(253+n)) return 6;
        if (i < 128 && narrow((i8)i) != n) return 7;
        u16 cell = 0;
        if (memory(-(i32)i, &cell) != (i ? n : 1) || cell != (i ? n : 1)) return 8;
    }
    volatile u32 last = 0;
    if (observed(81, &last) != 6 || last != 1 || also_live(64) != 6) return 9;
    return 0;
}

global u32 test_main() {
    return test_entry();
}
