// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// GCC uses -msoft-float; these explicit boundaries carry floating bits in
// integer registers while the Cross unit can use its hardware FPU.
union transport_bits { f64 number; u64 word; };
[[abi("soft_o32")]] global f64 c_soft_return(u32 high, u32 low);
[[abi("soft_o32")]] global f64 c_soft_echo(u32 tag, f64 number);
global u32 c_soft_calls();
[[abi("soft_o32"),noinline]] global f64 x_soft_return(u32 high, u32 low) {
    union transport_bits r;
    r.word = ((u64)high << 32u32) | (u64)low;
    return r.number;
}
[[abi("soft_o32"),noinline]] global f64 x_soft_echo(u32 tag, f64 number) { return number; }
global u32 high_bits = 0xc0040000u32;
global u32 low_bits = 0x80000001u32;
global u32 test_entry() {
    union transport_bits r;
    r.word = ((u64)high_bits << 32u32) | (u64)low_bits;
    if (c_soft_return(high_bits,low_bits) * 2.0 != r.number * 2.0) return 1u32;
    if (c_soft_echo(7u32, r.number) * 2.0 != r.number * 2.0) return 2u32;
    return c_soft_calls();
}
