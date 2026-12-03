// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile u32 source_word;

[[noinline]] static u16 upper() { return (u16)(source_word >> 16); }
[[noinline]] static u16 lower() { return (u16)source_word; }
[[noinline]] static u16 either(in bool high) {
    if (high) return (u16)(source_word >> 16);
    return (u16)source_word;
}

[[noinline]] global u32 residue(in u16 divisor) { return (u32)(upper() % divisor); }
[[noinline]] global u32 unproven(in u16 divisor, in bool first) {
    return (u32)(lower() % divisor) + (u32)either(first);
}
[[noinline]] global i32 signed_ratio(in i16 a, in i16 b) { return a / b; }
[[noinline]] global u32 field(in u32 n) { return (u32)(u16)n & 0xff0u32; }

// The unsigned product and shift wrap at 32 bits. Reinterpreting the
// result as signed may set the sign bit when the operands are wide.
[[noinline]] global i32 bounded(in u8 x, in u8 y, in u16 d) {
    return (i32)((((u32)x * (u32)y) << 3) + 11u32) / (i32)d;
}
[[noinline]] global i32 full(in u32 x, in u32 y, in u16 d) {
    return (i32)(((x * y) << 3) + 11u32) / (i32)d;
}

// A narrow copy may share the W view while the full source stays live.
// A simultaneous X view still has to preserve its high half.
[[noinline]] global u64 retain(in u64 input, in u32 *word, in u16 *half) {
    const u32 sum = (u32)input + 0xfee1u32;
    *word = sum;
    *half = (u16)sum;
    return input + (u64)(i64)(i16)sum;
}

[[noinline, link_name("limited_step")]] global i32 limited_step(in i16 *p, in i16 v, in i16 *saved) {
    if (v > *p) v = *p;
    else if ((i32)v < -(i32)*p) v = (i16)(-(i32)*p);
    *saved = v;
    return (i32)v;
}

global u32 test_main() {
    source_word = 0xf1288037u32;
    if (residue(257u16) != 56u32 || residue(65535u16) != 61736u32) return 1;
    if (unproven(13u16, 1 != 0) != 61747u32 || unproven(13u16, 0 != 0) != 32834u32) return 2;
    if (signed_ratio((i16)0x8000u16, 3i16) != -10922i32 || signed_ratio(17i16, -4i16) != -4i32) return 3;
    if (field(source_word) != 48u32) return 4;
    if (bounded(255u8, 255u8, 257u16) != 2024i32 || bounded(0u8, 1u8, 10u16) != 1i32) return 5;
    if (full(0x10000000u32, 1u32, 7u16) != -306783376i32 ||
        full(0x20000000u32, 1u32, 7u16) != 1i32) return 6;
    u32 word;
    u16 half;
    if (retain(0x87654321abcde002u64, &word, &half) != 0x87654321abcdbee5u64 ||
        word != 0xabcedee3u32 || half != 0xdee3u16) return 7;
    i16 limit = 97;
    i16 saved;
    if (limited_step(&limit, -120, &saved) != -97 || saved != -97) return 8;
    limit = -13;
    if (limited_step(&limit, 4, &limit) != -13 || limit != -13) return 9;
    return 0;
}
