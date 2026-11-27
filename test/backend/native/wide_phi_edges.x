// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Keep the reduced kernel callable with run-time inputs at the size presets.
global volatile u32 input_a;

[[noinline]]
global u32 k_f7(in u32 a, in u32 b, in u32 c) {
    u64 A = ((u64)a << 32) | (u64)(b ^ 0x9e3779b9u32);
    u128 t1 = ((0xfffffffffffffffffffffffffffff879u128 > 0x3fe00000000000000000000000u128) ? ((u128)A) : 0x0u128);
    u64 t2 = $::rotr(((((i64)((i8)((u64)(t1 >> 56)))) != ((i64)0x0u64)) ? ((u64)(t1 >> 85)) : (((u64)(t1 >> 85)) + 0x1u64)), c);
    u128 t3 = ((t1 | (t1 ^ (t1 | (((u128)A) << 46)))) << 85);
    u32 t4 = ((u32)$::ctz(((u32)(((i32)0x1ffu32) >> 31))));
    return t4 ^ (u32)(t2 ^ (t2 >> 32)) ^ (u32)(t1 ^ (t1 >> 32) ^ (t1 >> 64) ^ (t1 >> 96)) ^ (u32)(t3 ^ (t3 >> 32) ^ (t3 >> 64) ^ (t3 >> 96));
}

global volatile u128 int_input = 0x123456789abcdeffedcba9876543210u128;
global volatile f128 float_input = 3.25f128;
global volatile u128 int_output;
global volatile f128 float_output;

[[noinline]] global u64 word(in u64 v) { return v ^ 0x13579bdfu64; }

[[noinline]] global u64 integer_join(in u32 choice, in u64 v) {
    u64 scalar;
    u128 wide;
    if (choice) {
        wide = int_input;
        scalar = word(v);
    } else {
        wide = 91u128;
        scalar = v;
    }
    int_output = wide;
    return scalar;
}

// Keep a scalar in XMM0 across the edge. Both its PHI neighbor and the
// binary128 PHI can require a memory-to-memory transfer.
[[noinline]] global f64 floating_join(in u32 choice, in f64 v) {
    register f64 held "xmm0";
    f64 scalar;
    f128 wide;
    if (choice) {
        wide = float_input;
        scalar = v + 2.5f64;
        held = v;
    } else {
        wide = 0.75f128;
        scalar = v;
        held = 1.0f64;
    }
    f64 result = held + scalar;
    float_output = wide;
    return result;
}

#ifdef HOST_ABI
[[abi(HOST_ABI)]]
#endif
global i32 wide_phi_entry() {
    if (integer_join(1, 0x7777u64) != 0x1357eca8u64 ||
        int_output != 0x123456789abcdeffedcba9876543210u128) return 1;
    if (integer_join(0, 0x7777u64) != 0x7777u64 || int_output != 91u128) return 2;
    if (floating_join(1, 11.5f64) != 25.5f64 || float_output != 3.25f128) return 3;
    if (floating_join(0, 11.5f64) != 12.5f64 || float_output != 0.75f128) return 4;
    input_a = 0x1u32;
    if (k_f7(input_a, 0x3u32, 5) != 0xa144bf74u32) return 5;
    input_a = 0x12345678u32;
    if (k_f7(input_a, 0x9abcdef0u32, 43) != 0x309f6065u32) return 6;
    input_a = 0x0u32;
    if (k_f7(input_a, 0xfffffffau32, 0) != 0xa9a4bf72u32) return 7;
    return 0;
}
