// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Coalesced views of one value that stay live across a call.

global volatile u32 observed;

[[abi("o32"), noinline]]
static void record(in u32 word) { observed ^= word; }

[[abi("o32"), noinline]]
static u64 mix(in u64 x, in u32 y) { return (x ^ (u64)y) * 0x9e3779b97f4a7c15u64; }

[[abi("o32"), noinline]]
global u32 views_across_mix(in u32 a, in u32 b, in u32 c) {
    u64 A = a;
    u64 B = ((u64)c << 29) ^ (u64)b ^ 0x0123456789abcdefu64;
    u64 t1 = A > 0u64 ? 0xe7u64 : 0xe8u64;
    u64 t2 = ((u64)a << (((u32)(B >> 12) + ((u32)(t1 >> 12) >> 16)) & 0x3fu32)) *
        (t1 + B != 0u64 ? 0x1eu64 : 0x1du64);
    u64 t3 = (u64)$::bswap((u16)$::rotl((u64)(((u128)(u64)a * (u128)A) >> 64), 0x25u32));
    u64 t4 = 0;
    t4 ^= mix(A, (u32)t4 ^ a);
    t4 += (u64)c == (u64)a ? 0xffffffffffffffffu64 : 0u64;
    u64 t5[4];
    for (u32 i = 0u32; i < 4u32; i = i + 1u32) { t5[i] = 0x7fu64; }
    t5[(b % 0x8000u32) & 3u32] = (u64)((i64)B >> 40) & 0x1ffffffu64;
    t5[(u32)((i32)(u32)A >> ((u32)(A >> 21) & 0x1fu32)) & 3u32] = (u64)(i64)(i16)t3;
    return (u32)(t1 ^ (t1 >> 32)) ^ (u32)(t2 ^ (t2 >> 32)) ^ (u32)(t3 ^ (t3 >> 32)) ^
        (u32)(t4 ^ (t4 >> 32)) ^ (u32)t5[2];
}

[[abi("o32"), noinline]]
global u32 views_across_record(in u32 a, in u32 b, in u32 c) {
    u64 B = a;
    u64 t1 = b;
    u64 t2 = c;
    u32 t3 = 0;
    if ((i32)b <= (i32)b || (i32)0x31u32 < (i32)b) {
        t3 = (u32)(u16)(u32)(((u64)c * (u64)(u32)t2) >> 32) >> 17;
    } else {
        t3 ^= (u32)(B >> 10);
    }
    u128 t4 = 0x1fff8u128 * (u128)B;
    record((u32)t4 ^ a);
    t4 += (u128)t2 << 56;
    u128 t6 = B;
    u32 t7 = 0;
    while (t7 != 0u32) { t6 = ~t4 | (0x17u128 ^ ((u128)t1 << 53)); t7 = t7 - 1u32; }
    return t3 ^ (u32)(t6 ^ (t6 >> 32) ^ (t6 >> 64) ^ (t6 >> 96));
}

global i32 test_entry() {
    if (views_across_mix(0x01234567u32, 0x9eadbabeu32, 0x2f313337u32) != 0x111109e7u32) return 1;
    if (views_across_mix(0x800001ffu32, 0x12345678u32, 0u32) != 0xc4000098u32) return 2;
    if (views_across_mix(0u32, 0u32, 0u32) != 0x00000097u32) return 3;
    if (views_across_mix(0xffffffffu32, 0x7fffffffu32, 0x80000000u32) != 0xffffff67u32) return 4;
    if (views_across_record(0x01234567u32, 0x9eadbabeu32, 0x2f313337u32) != 0x01234567u32) return 5;
    if (views_across_record(0x800001ffu32, 0x12345678u32, 0u32) != 0x800001ffu32) return 6;
    if (views_across_record(0xffffffffu32, 0x7fffffffu32, 0x80000000u32) != 0xffffffffu32) return 7;
    return 0;
}
