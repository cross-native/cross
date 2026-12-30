// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that only pass through a member of another kind of register.
// test_entry returns zero when every result is right.

union Word { f32 f; i32 i; u32 u; };
union Wide { f64 f; u64 u; };

[[noinline, runtime_only]] global i32 whole(u32 x) {
    union Word word;
    word.u = x;
    word.f = word.f;
    return word.i + 1;
}
[[noinline, runtime_only]] global f64 number(const u8 *p, u32 integer) {
    union Word word;
    word.u = (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3];
    return integer ? (f64)word.i : (f64)word.f;
}
[[noinline, runtime_only]] global f64 same(f64 x, f64 y) {
    union Wide wide;
    wide.f = x;
    const u64 bits = wide.u;
    wide.u = bits;
    return wide.f + y;
}

global i32 test_entry() {
    const u8 bytes[4] = {0x40, 0x49, 0x0f, 0xdb};
    if (whole(0x7fc00001u32) != 0x7fc00002) return 1;
    if (whole(0xffffffffu32) != 0) return 2;
    if (number(bytes, 1u32) != 1078530011.0f64) return 3;
    if (number(bytes, 0u32) != (f64)3.14159274101257324f32) return 4;
    if (same(1.5f64, 2.25f64) != 3.75f64) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
