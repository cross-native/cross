// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#if defined(TEST_SYSV)
#define PAIR_ABI "sysv_abi"
#elif defined(TEST_WIN64)
#define PAIR_ABI "ms_abi"
#else
#define PAIR_ABI "x"
#endif

[[abi(PAIR_ABI), noinline]] global u128 pair_left(in u128 x, in u32 count) {
    return x << count;
}
[[abi(PAIR_ABI), noinline]] global u128 pair_right(in u128 x, in u128 count) {
    return x >> count;
}
[[abi(PAIR_ABI), noinline]] global i128 pair_signed(in i128 x, in u32 count) {
    return x >> count;
}
[[abi(PAIR_ABI), noinline]] global u128 pair_arithmetic(in u128 x, in u128 y, in u32 add) {
    if (add) return x + y;
    return x - y;
}
[[abi(PAIR_ABI), noinline]] global u32 field(in i64 x) {
    return (u32)(x >> 19);
}
[[abi(PAIR_ABI), noinline]] global u32 filled_field(in i64 x) {
    return (u32)(x >> 48);
}

global void pair_results(in u64 low, in u64 high, in u32 count, in u64* output) {
    const u128 x = ((u128)high << 64) | (u128)low;
    const u128 y = ((u128)low << 64) | (u128)high;
    const u128 left = pair_left(x, count);
    const u128 right = pair_right(x, (1u128 << 90) | (u128)count);
    const u128 arithmetic = (u128)pair_signed((i128)x, count);
    const u128 add = pair_arithmetic(x, y, 1u32);
    const u128 sub = pair_arithmetic(x, y, 0u32);
    output[0] = (u64)left;
    output[1] = (u64)(left >> 64);
    output[2] = (u64)right;
    output[3] = (u64)(right >> 64);
    output[4] = (u64)arithmetic;
    output[5] = (u64)(arithmetic >> 64);
    output[6] = (u64)add;
    output[7] = (u64)(add >> 64);
    output[8] = (u64)sub;
    output[9] = (u64)(sub >> 64);
    output[10] = (u64)field((i64)high);
    output[11] = (u64)filled_field((i64)high);
}
