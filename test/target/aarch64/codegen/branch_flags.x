// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

u8 bytes[4] = { 19, 32, 17, 41 };

[[noinline, runtime_only]] static u8 *lookup(i32 i) {
    return &bytes[i];
}

[[noinline, runtime_only]] static i32 missing(i32 i, u8 *p) {
    return p ? -i : -5;
}

[[noinline, runtime_only]] global i32 classify(i32 i) {
    u8 *p;
    if (i < 0 ? ((p = (u8 *)0) != (u8 *)0) : (((p = lookup(i))[1] & 15) != 0))
        return *p;
    return missing(i, p);
}

[[noinline, runtime_only]] global i32 smaller(i64 a, i64 b, i32 pick) {
    u64 value = pick ? (u64)(a < b) : (u64)(a > b);
    if (!value) return 1;
    return missing(pick, bytes);
}

global u32 test_main() {
    if (classify(-1) != -5 || classify(0) != 0 || classify(1) != 32 || classify(2) != 17) return 1;
    if (smaller(1, 2, 1) != -1 || smaller(2, 2, 1) != 1) return 2;
    if (smaller(0x100000000i64, 1, 0) != 0 || smaller(-5, 1, 0) != 1) return 3;
    return 0;
}
