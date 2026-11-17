// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bytes and halfwords convert to floating values as the words their
// signedness extends them to. A load already extends what it reads, so
// `halves` and `bytes` convert their loads with no further extension; the
// truncated sum of `wrapped` needs one. test_entry returns zero when every
// result matches.

[[noinline]] global f32 halves(in const i16 *signed_values, in const u16 *unsigned_values,
                               in u32 count) {
    f32 sum = 0.0f32;
    for (u32 i = 0u32; i < count; ++i) {
        sum = sum + (f32)signed_values[i] * 2.0f32 - (f32)unsigned_values[i];
    }
    return sum;
}

[[noinline]] global f64 bytes(in const i8 *signed_values, in const u8 *unsigned_values,
                              in u32 count) {
    f64 sum = 0.0f64;
    for (u32 i = 0u32; i < count; ++i) {
        sum = sum + (f64)signed_values[i] * 4.0f64 + (f64)unsigned_values[i];
    }
    return sum;
}

[[noinline]] global f32 wrapped(in i16 left, in i16 right) {
    return (f32)(i16)(left + right);
}

[[noinline]] global f32 unsigned_wrapped(in u16 left, in u16 right) {
    return (f32)(u16)(left + right);
}

global i16 signed_halves[4] = { -32768, -1, 7, 32767 };
global u16 unsigned_halves[4] = { 65535u16, 32768u16, 1u16, 40000u16 };
global i8 signed_bytes[4] = { -128, -1, 5, 127 };
global u8 unsigned_bytes[4] = { 255u8, 128u8, 0u8, 200u8 };

global u32 test_entry() {
    // 2 * (-32768 - 1 + 7 + 32767) - (65535 + 32768 + 1 + 40000) = 10 - 138304.
    if (halves(signed_halves, unsigned_halves, 4u32) != -138294.0f32) return 1u32;
    // 4 * (-128 - 1 + 5 + 127) + (255 + 128 + 0 + 200) = 12 + 583.
    if (bytes(signed_bytes, unsigned_bytes, 4u32) != 595.0f64) return 2u32;
    if (wrapped(30000, 30000) != -5536.0f32) return 3u32;
    if (wrapped(-2, 1) != -1.0f32) return 4u32;
    if (unsigned_wrapped(40000u16, 40000u16) != 14464.0f32) return 5u32;
    if (unsigned_wrapped(65535u16, 0u16) != 65535.0f32) return 6u32;
    return 0u32;
}
