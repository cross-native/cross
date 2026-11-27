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

[[abi("word_carriers"), noinline, runtime_only]]
global u32 last_stack_word(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f,
                           u32 unused, u32 last) {
    return last;
}

[[abi("word_carriers"), noinline, runtime_only]]
global u32 weigh_split(u32 a, u32 b, u32 c, u32 d, u32 e, u64 pair, u32 last) {
    return a + 3u32*b + 5u32*c + 7u32*d + 11u32*e +
        13u32*(u32)(pair >> 32u32) + 17u32*(u32)pair + 19u32*last;
}
[[abi("word_carriers"), noinline, runtime_only]]
global u32 relay_split(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f) {
    u64 pair = ((u64)a << 32u32) | (u64)b;
    return 1u32 + weigh_split(b, c, d, e, f, pair, a);
}

[[abi("o32"), noinline, runtime_only]]
global u32 keep_word(u32 x) { return x ^ 7u32; }

[[abi("mixed_results"), noinline, runtime_only]]
global u32 stack_word(u32 x) { return keep_word(x) + 1u32; }

[[abi("mixed_results"), noinline, runtime_only]]
global u64 mixed_result(u64 x) {
    return x ^ (u64)keep_word((u32)(x >> 32u32));
}

[[noinline, runtime_only]]
global u32 read_mixed(u32 count, u64 x) {
    volatile u32 saved[count];
    saved[count - 1u32] = stack_word(5u32);
    u64 r = mixed_result(x);
    return (r == 0x123456788888888fu64 && saved[count - 1u32] == 3u32) ? 0u32 : 1u32;
}

[[abi("mixed_results"), noinline, runtime_only]]
global f64 stack_double(u32 x) { return -(f64)x - 0.25; }

[[abi("word_carriers"), noinline, runtime_only]]
global u64 widen_unsigned(u16 x) { return (u64)x; }
[[abi("word_carriers"), noinline, runtime_only]]
global i64 widen_signed(i16 x) { return (i64)x; }

[[abi("o32"), noinline, runtime_only]]
global f32 single_result(u32 x) { return (f32)x + 0.5f32; }
[[abi("o32"), noinline, runtime_only]]
global f64 double_result(u32 x) { return (f64)x - 1.25; }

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
    if (relay_split(1u32, 2u32, 3u32, 4u32, 5u32, 6u32) != 199u32) return 6u32;
    if (read_mixed(5u32, 0x123456789abcdef0u64)) return 7u32;
    if (widen_unsigned(0xff81u16) != 0xff81u64) return 8u32;
    if (widen_signed(-129i16) != -129i64) return 9u32;
    if (single_result(123u32) != 123.5f32 || double_result(77u32) != 75.75) return 10u32;
    if (stack_double(35u32) != -35.25) return 11u32;
    return 0u32;
}
