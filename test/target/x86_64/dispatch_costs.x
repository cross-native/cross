// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct Row {
    u64 key;
    u64 payload;
    u8 mark;
} Row;

[[noinline]]
global const Row *offset(const Row *base, i32 relative) {
    return base + relative;
}

[[noinline]]
global u64 lookup(const Row *row, i32 index) {
    if (!(index <= -12)) {
        if (!(row->mark == 29u8)) return row->key;
        return row->payload;
    }
    return 7u64;
}

[[noinline]]
global u64 retain(const Row *row) {
    u8 id = row->mark;
    if (id == 37u8) return row->key;
    return row->payload + id;
}

[[noinline]]
global u64 observed(const volatile u8 *tag, const Row *row) {
    if (*tag == 29u8) return row->payload;
    return row->key;
}

[[noinline]]
global u64 choose(const Row *p, u32 mode, u32 packed) {
    if (mode == 0u32) return p[(packed >> 4u32) & 3u32].payload;
    if (mode == 1u32) return p[(packed >> 6u32) & 3u32].key;
    if (mode == 2u32) return p[(packed >> 8u32) & 3u32].payload;
    return 55u64;
}

[[abi("sysv_abi")]]
global i32 test_entry() {
    Row rows[4] = {{2u64, 5u64, 29u8}, {7u64, 11u64, 37u8},
                   {13u64, 17u64, 2u8}, {19u64, 23u64, 0u8}};
    if (offset(rows + 2, -2) != rows || offset(rows, 3) != rows + 3) return 1;
    if (lookup(rows, -11) != 5u64 || lookup(rows + 1, 4) != 7u64) return 2;
    if (lookup((const Row *)0, -12) != 7u64) return 3;
    if (retain(rows) != 34u64 || retain(rows + 1) != 7u64) return 4;
    if (choose(rows, 0u32, 0x1b0u32) != 23u64) return 5;
    if (choose(rows, 1u32, 0x1b0u32) != 13u64) return 6;
    if (choose(rows, 2u32, 0x1b0u32) != 11u64) return 7;
    if (choose((const Row *)0, 3u32, 0u32) != 55u64) return 8;
    if (observed(&rows[0].mark, rows) != 5u64 || observed(&rows[2].mark, rows) != 2u64) return 9;
    return 0;
}
