// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u64 sum_offset(in u64 x, in u64 y) { return (x - 101u64) + y; }
[[noinline]] global u32 sum_wrap(in u32 x, in u32 y) { return (x + 0x80000000u32) + y; }
[[noinline]] global u64 sum_large(in u64 x, in u64 y) { return (x + 0x80000000u64) + y; }
[[noinline]] global void store_constants(in u64* dst, in uptr i) {
    dst[i] = 0xfffffffffffffff1u64;
    dst[i+1] = 0x1234567887654321u64;
    ((u32*)dst)[i+6] = 0u32;
    ((u16*)dst)[i+16] = 0xfffdu16;
    ((u8*)dst)[i+48] = 0xedu8;
}
[[noinline]] global f64 offset_zero(in u64 n, in f64 x) {
    return x + ((n & 4u64) == 0u64 ? 0.75 : -0.5);
}
[[abi("sysv_abi")]] global u32 checked_scalars(in u64 x, in u64 y, in u64* dst) {
    store_constants(dst, 0);
    if (sum_offset(x, y) != x + y - 101u64) return 1;
    if (sum_wrap((u32)x, (u32)y) != (u32)(x + y + 0x80000000u64)) return 2;
    if (sum_large(x, y) != x + y + 0x80000000u64) return 3;
    return 0;
}
[[abi("sysv_abi")]] global f64 checked_offset(in u64 n, in f64 x) { return offset_zero(n, x); }
