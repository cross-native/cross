// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 source = 0x01020304u32;
global volatile u64 destination = 0u64;

[[noinline]] global u32 swapped_load(in u32 addend) {
    u32 raw = source;
    return $::bswap(raw) + addend;
}

[[noinline]] global void swapped_store(in volatile u64 *destination, in u64 value) {
    *destination = $::bswap(value);
}

global i32 movbe_entry() {
    if (swapped_load(1u32) != 0x04030202u32) return 1;
    swapped_store(&destination, 0x0102030405060708u64);
    if (destination != 0x0807060504030201u64) return 2;
    return 0;
}
