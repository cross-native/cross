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
[[abi(PAIR_ABI), noinline]] global u128 pair_product(in u128 x, in u128 y) {
    return x * y;
}
[[abi(PAIR_ABI), noinline]] global i128 signed_product(in i64 x, in i64 y) {
    return (i128)x * (i128)y;
}
[[abi(PAIR_ABI), noinline]] global u128 unsigned_product(in u64 x, in u64 y) {
    return (u128)x * (u128)y;
}
// The effective counts are 19 and 8. Neither literal fits a byte.
[[abi(PAIR_ABI), noinline]] global u32 field(in i64 x) {
    return (u32)(x >> 1043);
}
[[abi(PAIR_ABI), noinline]] global u8 byte_field(in u32 x) {
    return (u8)(x >> 1000);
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
    const u128 product = pair_product(x, y);
    const u128 signed_wide = (u128)signed_product((i64)low, (i64)high);
    const u128 unsigned_wide = unsigned_product(low, high);
    output[10] = (u64)product;
    output[11] = (u64)(product >> 64);
    output[12] = (u64)signed_wide;
    output[13] = (u64)(signed_wide >> 64);
    output[14] = (u64)unsigned_wide;
    output[15] = (u64)(unsigned_wide >> 64);
    output[16] = (u64)field((i64)high);
    output[17] = (u64)filled_field((i64)high);
    output[18] = (u64)byte_field((u32)low);
}

[[abi(PAIR_ABI), noinline]] global u128 unsigned_quotient(in u128 n, in u128 d) { return n / d; }
[[abi(PAIR_ABI), noinline]] global u128 unsigned_rest(in u128 n, in u128 d) { return n % d; }
[[abi(PAIR_ABI), noinline]] global i128 signed_quotient(in i128 n, in i128 d) { return n / d; }
[[abi(PAIR_ABI), noinline]] global i128 signed_rest(in i128 n, in i128 d) { return n % d; }

[[abi(PAIR_ABI), noinline]] global u128 unsigned_both(in u128 n, in u128 d) {
    const u128 r = n % d;
    return (n / d) * 31u128 + r;
}
[[abi(PAIR_ABI), noinline]] global u128 signed_both(in i128 n, in i128 d) {
    const i128 q = n / d;
    return (u128)q * 31u128 + (u128)(n % d);
}

[[abi(PAIR_ABI), noinline]] global i128 quotient_seven(in i128 n) { return n / 7i128; }
[[abi(PAIR_ABI), noinline]] global i128 positive_rest(in u64 n, in i128 d) { return (i128)n % d; }
[[abi(PAIR_ABI), noinline]] global i128 positive_both(in u64 n, in u64 d) {
    return (i128)n / (i128)(d | 1u64);
}

[[abi(PAIR_ABI), noinline]] global void memory_divide(in const i128* numerator,
        in const i128* divisor, in i128* result) {
    *result = *numerator / *divisor;
}
[[abi(PAIR_ABI), noinline]] global void observed_divide(in const volatile i128* numerator,
        in const i128* divisor, in volatile i128* result) {
    *result = *numerator / *divisor;
}
global void checked_memory_divide(in const i128* n, in const i128* d, in i128* result) {
    memory_divide(n, d, result);
}
global void checked_observed_divide(in const i128* n, in const i128* d, in i128* result) {
    observed_divide(n, d, result);
}

global void division_results(in u64 nlo, in u64 nhi, in u64 dlo, in u64 dhi, in u64* output) {
    const u128 n = ((u128)nhi << 64) | (u128)nlo;
    const u128 d = ((u128)dhi << 64) | (u128)dlo;
    const u128 q = unsigned_quotient(n, d);
    const u128 r = unsigned_rest(n, d);
    const i128 sq = signed_quotient((i128)n, (i128)d);
    const i128 sr = signed_rest((i128)n, (i128)d);
    output[0] = (u64)q;
    output[1] = (u64)(q >> 64);
    output[2] = (u64)r;
    output[3] = (u64)(r >> 64);
    output[4] = (u64)sq;
    output[5] = (u64)((u128)sq >> 64);
    output[6] = (u64)sr;
    output[7] = (u64)((u128)sr >> 64);
    const u128 both = unsigned_both(n, d);
    const u128 signed_value = signed_both((i128)n, (i128)d);
    output[8] = (u64)both;
    output[9] = (u64)(both >> 64);
    output[10] = (u64)signed_value;
    output[11] = (u64)(signed_value >> 64);
    const u128 seven = (u128)quotient_seven((i128)n);
    const u128 rest = (u128)positive_rest(nlo, (i128)d);
    const u128 positive = (u128)positive_both(nlo, dlo);
    output[12] = (u64)seven;
    output[13] = (u64)(seven >> 64);
    output[14] = (u64)rest;
    output[15] = (u64)(rest >> 64);
    output[16] = (u64)positive;
    output[17] = (u64)(positive >> 64);
}
