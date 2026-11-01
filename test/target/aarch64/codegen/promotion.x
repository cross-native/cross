// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Integers narrower than 32 bits under the "promoted" ABI of custom_abi.xm,
// which places them as aapcs64 does in 32-bit carriers that the sender
// extends by type. promotion.c, which Clang compiles, reads the carriers of
// the arguments that Cross passes it in registers and on the stack, and of
// the results of Cross functions, as ints. test_main returns 0, or the
// number of the failed check.

// The bits above the narrow values that the checks pass.
volatile u32 noise = 0x12340000u32;

[[abi("aapcs64")]] {
    // Sets the stack argument slots that the next call of c_carriers reuses.
    global void c_fill(in i64 a, in i64 b, in i64 c, in i64 d, in i64 e, in i64 f,
                       in i64 g, in i64 h, in i64 i, in i64 j, in i64 k, in i64 l);
    global i32 c_checks();
}

[[abi("promoted")]] {
    // 0 when a to d, and g to j on the stack, hold the values of `round`.
    global i32 c_carriers(in i8 a, in u8 b, in i16 c, in u16 d, in u32 round, in u32 e,
                          in u32 f, in u32 unused, in i8 g, in u8 h, in i16 i, in u16 j);

    global i8 promoted_i8(in u32 v) { return (i8)v; }
    global u8 promoted_u8(in u32 v) { return (u8)v; }
    global i16 promoted_i16(in u32 v) { return (i16)v; }
    global u16 promoted_u16(in u32 v) { return (u16)v; }
}

global u32 test_main() {
    const i32 checked = c_checks();
    if (checked != 0) return 10u32 + (u32)checked;
    const u32 n = noise;
    // A narrow stack argument that only filled its low bytes would leave
    // the ones or zeros of c_fill above them.
    c_fill(-1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64,
           -1i64);
    if (c_carriers((i8)(n + 0x55u32), (u8)(n + 0xabu32), (i16)(n + 0x6834u32),
                   (u16)(n + 0xffffu32), 0u32, 0u32, 0u32, 0u32, (i8)(n + 0x55u32),
                   (u8)(n + 0xabu32), (i16)(n + 0x6834u32), (u16)(n + 0xffffu32)) != 0) {
        return 1u32;
    }
    c_fill(0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64);
    if (c_carriers((i8)(n + 0x80u32), (u8)(n + 0x80u32), (i16)(n + 0x8001u32),
                   (u16)(n + 0x8000u32), 1u32, 0u32, 0u32, 0u32, (i8)(n + 0x80u32),
                   (u8)(n + 0x80u32), (i16)(n + 0x8001u32), (u16)(n + 0x8000u32)) != 0) {
        return 2u32;
    }
    return 0u32;
}
