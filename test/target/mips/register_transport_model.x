// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

union double_view { f64 number; u64 bits; };
struct padded_word { u32 word; u64 : 0; };
struct packed_words { u16 half; u8 byte; u8 other; u32 word; };
global u64 floating_seed = 0xc004000080000001u64;
global u32 integer_seed = 0x87654321u32;

[[abi("word_carriers"), noinline]] global f64 word_result(u32 seed) {
    union double_view d;
    d.bits = floating_seed;
    return d.number * (f64)seed;
}
[[abi("word_carriers"), noinline]] global f64 word_parameter(i32 tag, f64 number) {
    return number * 2.0 + (f64)tag;
}
[[noinline]] global f64 use_word_result(u32 seed) { return word_result(seed) * 2.0; }
[[abi("word_carriers"), noinline]] global u32 packed_parameter(struct packed_words r) {
    return (u32)r.half + (u32)r.byte * 257u32 + (u32)r.other * 65537u32 + r.word;
}
[[noinline]] global u32 send_packed(u16 half, u8 byte, u32 word) {
    struct packed_words r = { half, byte, byte, word };
    return packed_parameter(r);
}

// Each shipped Cross ABI also exercises its integer-register record rules.
[[abi("x32"), noinline]] global u32 cross_words32(struct packed_words r) {
    return (u32)r.half + (u32)r.byte + (u32)r.other + r.word;
}
[[abi("eabi32"), noinline]] global u32 embedded_words(struct packed_words r) {
    return (u32)r.half + (u32)r.byte + (u32)r.other + r.word;
}
[[noinline]] global u32 send_cross_words(u16 half, u8 byte, u32 word) {
    struct packed_words r = { half, byte, byte, word };
    return cross_words32(r) + embedded_words(r);
}

[[abi("x32"), noinline]] global u32 padded_parameter(struct padded_word r) { return r.word; }
[[noinline]] global u32 send_padded(u32 word) {
    struct padded_word r = { word };
    return padded_parameter(r);
}

global u32 test_entry() {
    union double_view d;
    d.bits = floating_seed;
    if (word_parameter(3i32, d.number) != d.number * 2.0 + 3.0) return 1u32;
    if (use_word_result(3u32) != d.number * 6.0) return 2u32;
    const u32 s = integer_seed;
    const u16 h = (u16)s;
    const u8 b = (u8)(s >> 16u32);
    if (send_packed(h, b, s) != (u32)h + (u32)b * 65794u32 + s) return 3u32;
    if (send_cross_words(h, b, s) != ((u32)h + (u32)b * 2u32 + s) * 2u32) return 4u32;
    if (send_padded(s) != s || send_padded(0u32) != 0u32) return 5u32;
    return 0u32;
}
