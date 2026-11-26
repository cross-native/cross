// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global u64 operand_pressure(in u64 seed, in u64 rounds, in u8* output,
                            in const u8* input, in uptr count) {
    u64 a = seed;
    u64 b = seed ^ 0x85ebca77u64;
    u64 c = seed + 3u64;
    u64 d = seed + 5u64;
    u64 e = seed * 11u64;
    u64 f = seed * 17u64;
    u64 g = seed ^ 0xc2b2ae3du64;
    u64 h = seed * 19u64;
    u64 i = seed + 7u64;
    u64 j = seed + 13u64;
    u64 k = seed * 23u64;
    u64 l = seed + 29u64;
    for (u64 n = 0; n < rounds; n++) {
        const u64 divisor = (d & 1023u64) + 1u64;
        const u64 quotient = a / divisor;
        const u64 remainder = a % divisor;
        const i64 negative = 0i64 - (i64)(b >> 1);
        const i64 signed_divisor = (i64)((c & 255u64) + 1u64);
        const i64 signed_quotient = negative / signed_divisor;
        const i64 signed_remainder = negative % signed_divisor;
        const u128 product = ((u128)e) * ((u128)f);
        const i128 signed_product = ((i128)negative) * ((i128)signed_quotient);
        const u64 shifted = (g << (u32)(h & 63u64)) ^ (i >> (u32)(j & 63u64));
        const u8 byte = (u8)(quotient ^ remainder ^ l);
        $::memset(output, byte, count + 8);
        $::memcpy(output + 3, input + 1, count);
        a = quotient + e + (u64)product;
        b = remainder + shifted + k;
        c = c ^ (u64)signed_product ^ (u64)signed_remainder;
        d = d + (u64)(product >> 64) + n;
        e = e ^ (u64)(((u128)signed_product) >> 64) ^ l;
        f = f + (u64)signed_quotient + output[2];
        g = g + b;
        h = h ^ c;
        i = i + d;
        j = j ^ e;
        k = k + f;
        l = l ^ a;
    }
    return a ^ b ^ c ^ d ^ e ^ f ^ g ^ h ^ i ^ j ^ k ^ l;
}
