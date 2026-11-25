// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef CALL_ABI
#define CALL_ABI "o32"
#endif

// The wide arithmetic keeps integer values live across the variable shift's
// selects. A select whose result still needs emitter staging must not
// overwrite an allocated value in that scratch register.
[[abi(CALL_ABI), noinline]]
global u32 pressure_checksum(in u32 a, in u32 b, in u32 c) {
    u64 left = (u64)b;
    u64 right = ((u64)c << 29) ^ (u64)b;
    u32 salt = 0xfffff13eu32;
    u32 word = b;
    u32 rounds = b & 3u32;
    while (rounds != 0u32) {
        word = c & b;
        rounds = rounds - 1u32;
    }
    u8 low_byte = (u8)(word << 4);
    u128 product =
        ((0xfu128 << 97) + 0xfffffffffffffffffffffffffffffd24u128 * (u128)right) &
        ((8u128 + (u128)left) *
         (0xffffe000000000003fffffffffffffffu128 >> (a & 0x7fu32)));
    u32 steps = a & 7u32;
    while (steps != 0u32) {
        product = ((product > (u128)right ? (u128)left << 53 : product) -
                   (u128)left) & 0xffffffe000000000000000000fffffffu128;
        steps = steps - 1u32;
    }
    u32 quotient = (u32)((i32)(c | (u32)low_byte) /
                         (i32)(((salt >> 1) & 0xfffffffeu32) | 2u32));
    return salt ^ word ^ ((u32)(product >> 98) | quotient) ^ (u32)product;
}

[[abi(CALL_ABI)]]
global u32 test_entry() {
    if (pressure_checksum(0x80000000u32, 0xffffffffu32, 0x10u32) != 0xfffff3f6u32) {
        return 1u32;
    }
    return 0u32;
}
