// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]] global u32 unsigned_high(in u32 a, in u32 b) {
    return (u32)(((u64)a * (u64)b) >> 32u32);
}
[[noinline, runtime_only]] global i32 signed_high(in i32 a, in i32 b) {
    return (i32)(((i64)a * (i64)b) >> 32u32);
}
[[noinline, runtime_only]] global u32 scaled_high(in u32 a) {
    return (u32)(((u64)a * 119u64) >> 34u32);
}
[[noinline, runtime_only]] global i32 signed_scaled_high(in i32 a) {
    return (i32)(((i64)a * -1879048191i64) >> 35u32);
}

[[abi("sysv_abi"), link_name("multiply_high_entry")]] global i32 multiply_high_entry() {
    if (unsigned_high(0xffffffffu32, 0xffffffffu32) != 0xfffffffeu32) return 2;
    if (unsigned_high(0x80000000u32, 0x80000000u32) != 0x40000000u32) return 3;
    if (signed_high((-2147483647i32 - 1i32), 2147483647i32) != -1073741824i32) return 4;
    if (signed_high(-1, -1) != 0) return 5;
    if (unsigned_high(0xa1234567u32, 0xf0e0d0c0u32) != 0x979e9352u32) return 8;
    if (scaled_high(0xffffffffu32) != 29u32) return 6;
    if (signed_scaled_high(2147483647i32) != -117440512i32) return 7;
    return 1;
}
