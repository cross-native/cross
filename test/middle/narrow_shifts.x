// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Right shifts and comparisons of bytes and halfwords see no bits above them,
// whatever the register that a signed load, a parameter, or arithmetic left
// there. The expected values come from divisions of the numbers the bits stand
// for.

[[noinline]] global u32 loaded_half(const i16 *p) { return (u32)(u16)(*p >> 5) & 0x7ffu32; }
[[noinline]] global u32 loaded_byte(const i8 *p) { return (u32)(u8)(*p >> 3) & 0x1fu32; }
[[noinline]] global u32 loaded_word(const i16 *p) { return (u32)(u16)((u32)*p >> 5) & 0x7ffu32; }
[[noinline]] global i32 both_half(const i16 *p) { const i32 v = *p; return v * 3 + (i32)((u16)(v >> 5) & 0x7ff); }
[[noinline]] global i32 both_byte(const i8 *p) { const i32 v = *p; return v * 3 + (i32)((u8)(v >> 3) & 0x1f); }
[[noinline]] global i32 passed_half(i16 v) { return v * 3 + (i32)((u16)(v >> 9) & 0x7f); }
[[noinline]] global i32 passed_byte(i8 v) { return v * 3 + (i32)((u8)(v >> 6) & 3); }
[[noinline]] global i32 computed(i32 a, i32 b) { const i16 v = (i16)(a - b); return v + (i32)((u16)(v >> 4) & 0xfff); }
[[noinline]] global u32 top_bit(const i8 *p) { return (u32)(u8)(*p >> 7) & 1u32; }
[[noinline]] global bool set_byte(const u8 *p) { return (bool)*p; }
[[noinline]] global i32 set_signed(const i8 *p, i32 a) { if (*p) return a; return 0; }
[[noinline]] global bool is_minus(const i8 *p) { return *p == -56; }
[[noinline]] global bool is_high(const i8 *p) { return (u8)*p == 200; }
[[noinline]] global bool same_low(i32 a, i32 b) { return (u8)a == (u8)b; }
[[noinline]] global bool same_mixed(const i8 *p, i32 b) { return (u8)*p == (u8)b; }

// A zero test accepts either extension. A signed comparison does not.
[[noinline]] global u32 as_byte(const i8 *p) { return (u8)*p; }
[[noinline]] global u16 as_half(const i16 *p) { return (u16)*p; }
[[noinline]] global u32 masked_half(const i16 *p) {
    const i32 wide = *p;
    return wide & 65535;
}
[[noinline]] global u32 tagged_half(const i16 *p, u32 tag) {
    const i16 x = *p;
    return x ? tag | (u16)x : 0;
}
[[noinline]] global i32 signed_and_unsigned(const i16 *p) {
    const i16 x = *p;
    return x < 0 ? 65536 + (u16)x : (u16)x;
}
[[noinline]] global u32 partial(const i16 *p) { return (u32)*p & 0xffffffu32; }

struct halves { u16 low : 5; u16 middle : 7; u16 high : 4; };
union shared { i16 whole; struct halves parts; u8 bytes[2]; };
[[noinline]] global i32 sum_parts(const union shared *p) {
    return p->whole * 7 + p->parts.low * 3 + p->parts.middle * 5 + p->parts.high;
}

global const i16 steps[] = { 97, 1, 31, 255, 1024 };
global i32 passes = 5;

static i32 below(i32 value, i32 modulus) {
    const i32 rest = value % modulus;
    return rest < 0 ? rest + modulus : rest;
}

global u32 test_entry() {
    const i16 zero = 0;
    if (tagged_half(&zero, 65536u32) != 0) return 20;
    union shared one;
    one.whole = 1;
    const bool little = one.bytes[0] == 1;
    for (i32 v = -32768; v < 32768; v += steps[(u32)(v & 1023) % (u32)passes]) {
        const i16 half = (i16)v;
        const i8 byte = (i8)(v / 7);
        const i32 number = byte;
        if (as_byte(&byte) != (u32)below(number, 256)) return 15;
        const u32 raw = (u32)below(v, 65536);
        if (as_half(&half) != raw) return 21;
        if (masked_half(&half) != raw) return 16;
        if (tagged_half(&half, 65536u32) != (v ? raw + 65536u32 : 0u32)) return 17;
        if (signed_and_unsigned(&half) != (i32)raw + (v < 0 ? 65536 : 0)) return 18;
        if (partial(&half) != (u32)below(v, 16777216)) return 19;
        if (loaded_half(&half) != (u32)(below(v, 65536) / 32)) return 1;
        if (loaded_word(&half) != (u32)(below(v, 65536) / 32)) return 2;
        if (loaded_byte(&byte) != (u32)(below(number, 256) / 8)) return 3;
        if (both_half(&half) != v * 3 + below(v, 65536) / 32) return 4;
        if (both_byte(&byte) != number * 3 + below(number, 256) / 8) return 5;
        if (passed_half(half) != v * 3 + below(v, 65536) / 512) return 6;
        if (passed_byte(byte) != number * 3 + below(number, 256) / 64) return 7;
        if (computed(v, 0) != v + below(v, 65536) / 16) return 8;
        if (top_bit(&byte) != (number < 0 ? 1u32 : 0u32)) return 9;
        const u8 plain = (u8)below(number, 256);
        if (set_byte(&plain) != (number != 0) || set_signed(&byte, 77) != (number != 0 ? 77 : 0)) return 11;
        if (is_minus(&byte) != (number == -56) || is_high(&byte) != (number == -56)) return 12;
        if (!same_low(number, v / 7) || same_low(number + 1, v / 7)) return 13;
        if (!same_mixed(&byte, v / 7) || same_mixed(&byte, v / 7 - 1)) return 14;
        union shared mixed;
        mixed.whole = half;
        const i32 bits = below(v, 65536);
        const i32 low = little ? bits % 32 : bits / 2048;
        const i32 middle = little ? bits / 32 % 128 : bits / 16 % 128;
        const i32 high = little ? bits / 4096 : bits % 16;
        if (sum_parts(&mixed) != v * 7 + low * 3 + middle * 5 + high) return 10;
    }
    return 0;
}
global u32 test_main() { return test_entry(); }
