// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// On 32-bit MIPS at Os and Oz the second loop carries the exclusive-or of
// the low words of its 64-bit compare, and the low word's PHI stays unread.
[[noinline]]
static u32 carried_compare(in u32 b, in u32 c) {
    u64 key = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u128 wide = 0xf3becca82ede0623f1a8f4e53ebea4aau128;
    for (u32 i = 0u32; i < 4u32; i = i + 1u32) { wide = (((u128)key << 47) != wide) ? wide : wide >> 18; }
    u64 mask = ~$::rotr((u64)(i64)(i16)(u64)(wide >> 43), 5u32);
    u64 value = (u64)c;
    for (u32 i = 0u32; i < 4u32; i = i + 1u32) {
        value = (((((u64)(u8)key != 0u64) || ((value == key) || (0x17u32 != 0u32))) || (0x3ffu64 == 0u64))
                 ? 0xcf2e0d059f142d3u64 : 0xcf2e0d059f142d2u64) & mask;
    }
    return (u32)(value ^ (value >> 32)) ^ (u32)(wide ^ (wide >> 32) ^ (wide >> 64) ^ (wide >> 96));
}

global i32 test_entry() {
    if ($::runtime(carried_compare(0x12345678u32, 0x9abcdef0u32)) != 0x47753847u32) return 1;
    if ($::runtime(carried_compare(0u32, 0u32)) != 0x47753847u32) return 2;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
