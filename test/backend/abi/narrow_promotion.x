// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Integers narrower than 32 bits between Cross and narrow_promotion.c, which
// Clang compiles. A sysv_abi caller extends such an argument to 32 bits by
// its type, in a register and on the stack, and Clang callees rely on it;
// c_carriers reads the arguments it receives as the ints of their carriers.
// The "promoted" ABI of narrow_promotion.xm also extends results, which the C
// side reads as ints. A receiver relies on the extension of what it receives:
// cross_sum32 and cross_relay read the narrow arguments that the C side
// passes, and cross_checks reads promoted results. cross_checks returns 0, or
// the number of the failed check.

// The bits above the narrow values that the checks pass.
volatile u32 noise = 0x12340000u32;

[[abi("sysv_abi")]] typedef i64 (*c_unary)(in i8 x);

[[abi("sysv_abi")]] {
    global i64 c_i8(in i8 x);
    global i64 c_u8(in u8 x);
    global i64 c_i16(in i16 x);
    global i64 c_u16(in u16 x);
    global i64 c_bool(in bool x);
    // Sets the stack argument slots that the next call of c_carriers reuses.
    global void c_fill(in i64 a, in i64 b, in i64 c, in i64 d, in i64 e, in i64 f,
                       in i64 g, in i64 h, in i64 i, in i64 j);
    // 0 when a to d, and g to j, hold the values of `round`.
    global i32 c_carriers(in i8 a, in u8 b, in i16 c, in u16 d, in i64 round, in i64 f,
                          in i8 g, in u8 h, in i16 i, in u16 j);
    // A manual endpoint beside narrow arguments that the model places, in
    // a register and on the stack, which the C side reads as ints.
    global i64 c_manual(in u32 fixed "edi", in i8 x, in i64 c, in i64 d, in i64 e,
                        in i64 f, in u16 y);

    global i64 cross_mix(in i8 a, in u8 b, in i16 c, in u16 d, in i64 e, in i64 f,
                         in i8 g, in u8 h, in i16 i, in u16 j) {
        return (i64)a + (i64)b * 3i64 + (i64)c * 5i64 + (i64)d * 7i64 + e * 11i64 +
               f * 13i64 + (i64)g * 17i64 + (i64)h * 19i64 + (i64)i * 23i64 +
               (i64)j * 29i64;
    }

    global i8 cross_i8(in u32 v) { return (i8)v; }
    global u8 cross_u8(in u32 v) { return (u8)v; }
    global i16 cross_i16(in u32 v) { return (i16)v; }
    global u16 cross_u16(in u32 v) { return (u16)v; }

    global i64 cross_forward(in u32 v) { return c_i8((i8)(v + 1u32)); }

    global i32 cross_sum32(in i8 a, in u8 b, in i16 c, in u16 d) {
        return (i32)a + (i32)b * 3 + (i32)c * 5 + (i32)d * 7;
    }
    global i64 cross_relay(in i8 x) { return c_i8(x); }
}

volatile c_unary indirect = c_i8;

[[abi("promoted")]] {
    global i8 promoted_i8(in u32 v) { return (i8)v; }
    global u8 promoted_u8(in u32 v) { return (u8)v; }
    global i16 promoted_i16(in u32 v) { return (i16)v; }
    global u16 promoted_u16(in u32 v) { return (u16)v; }
    [[noinline]] global i8 promoted_low(in u32 v) { return (i8)v; }
    [[noinline]] global u16 promoted_half(in u32 v) { return (u16)v; }
}

[[abi("sysv_abi")]] global i32 cross_checks() {
    const u32 n = noise;
    if (c_i8((i8)(n + 0x80u32)) != -128i64) return 1;
    if (c_u8((u8)(n + 0xabu32)) != 171i64) return 2;
    if (c_i16((i16)(n + 0x8001u32)) != -32767i64) return 3;
    if (c_u16((u16)(n + 0xffffu32)) != 65535i64) return 4;
    if (c_bool((n & 0x40000u32) != 0u32) != 1i64) return 5;
    const c_unary f = indirect;
    if (f((i8)(n + 0xfeu32)) != -2i64) return 6;
    if ((i32)promoted_low(n + 0x80u32) + (i32)promoted_half(n + 0x8001u32) != 32641) return 9;
    if ((i64)promoted_low(n + 0xfeu32) != -2i64) return 10;
    // A narrow stack argument that only filled its low bytes would leave
    // the ones or zeros of c_fill above them.
    c_fill(-1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64);
    if (c_carriers((i8)(n + 0x55u32), (u8)(n + 0xabu32), (i16)(n + 0x6834u32),
                   (u16)(n + 0xffffu32), 0i64, 0i64, (i8)(n + 0x55u32), (u8)(n + 0xabu32),
                   (i16)(n + 0x6834u32), (u16)(n + 0xffffu32)) != 0) {
        return 7;
    }
    c_fill(-1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64, -1i64);
    if (c_manual(n, (i8)(n + 0x80u32), 0i64, 0i64, 0i64, 0i64, (u16)(n + 0x8001u32)) !=
        -128i64 * 65536i64 + 0x8001i64) {
        return 11;
    }
    c_fill(0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64, 0i64);
    if (c_carriers((i8)(n + 0x80u32), (u8)(n + 0x80u32), (i16)(n + 0x8001u32),
                   (u16)(n + 0x8000u32), 1i64, 0i64, (i8)(n + 0x80u32), (u8)(n + 0x80u32),
                   (i16)(n + 0x8001u32), (u16)(n + 0x8000u32)) != 0) {
        return 8;
    }
    return 0;
}

[[abi("extended_byte")]] global i64 c_extended(in u32 fixed "edi", in u8 value);
[[abi("sysv_abi")]] global i64 mixed_extended(in u32 value) {
    return c_extended(9u32, (u8)value);
}
