// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// GCC and Cross call each other with the same records and floating scalars.
struct word_record { u32 first; u32 second; };
struct stored_words { u32 words[4]; };
struct float_record { f32 first; f32 second; };
struct byte_record { u16 half; u8 first; u8 second; u32 last; };
struct short_record { u8 first; u8 second; u8 third; };
struct nested_record { struct short_record bytes; u16 half; };
struct volatile_record { volatile u32 first; u32 second; };
struct wide_record { u64 first; u64 second; };
union double_view { f64 number; u64 bits; };

global u32 c_tag(u32 value);
global u32 c_stored(struct stored_words r, u32 tag);
global u32 c_words(struct word_record r);
global f32 c_singles(i32 tag, struct float_record r);
global u32 c_bytes(struct byte_record r);
global u32 c_short(struct short_record r);
global u32 c_nested(struct nested_record r);
global f64 c_double(i32 tag, f64 number);
global u32 c_transport_calls();
global u32 c_volatile(struct volatile_record r);
global u32 c_partial(i32 a, i32 b, i32 c, struct word_record r);
global u64 c_partial_wide(i32 a, i32 b, i32 c, i32 d, i32 e, i32 f, i32 g, struct wide_record r);
global void c_touch(struct word_record *r);

struct mixed_record { u32 tag; f64 weight; };
struct odd_record { u8 data[5]; };
global u32 c_stack_record(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g,
                          u32 h, struct mixed_record m, struct odd_record tail);
global u32 x_stack_record(u32 a, u32 b, u32 c, u32 d, u32 e, u32 f, u32 g,
                          u32 h, struct mixed_record m, struct odd_record tail) {
    return a+b+c+d+e+f+g+h + m.tag + (m.weight == 5.25 ? 21u32 : 0u32) +
           (u32)tail.data[0] * 257u32 + (u32)tail.data[2] * 17u32 + (u32)tail.data[4];
}
global u32 x_relay_record(struct mixed_record m, struct odd_record tail) {
    return c_stack_record(1u32,2u32,3u32,4u32,5u32,6u32,7u32,8u32,m,tail);
}

// Larger than either C ABI's register result, with a naturally aligned double.
struct hidden_record { u32 first; f64 weight; u32 last; u8 tail[5]; };
global struct hidden_record c_hidden(u32 v);
global struct hidden_record x_hidden(u32 v) {
    struct hidden_record r = { v + 11u32, (f64)v + 0.25, v ^ 0x3507u32, { 9u8, 7u8, 5u8, 3u8, 1u8 } };
    return r;
}
global struct hidden_record x_forward_hidden(u32 v) { return c_hidden(v); }

global u32 c_varargs(f64 first, ...);

global u32 transport_seed = 0x89abcdefu32;

global u32 x_words(struct word_record r) { return r.first ^ (r.second * 3u32); }
global f32 x_singles(i32 tag, struct float_record r) { return r.first * 2.0f32 + r.second + (f32)tag; }
global u32 x_bytes(struct byte_record r) {
    return (u32)r.half + (u32)r.first * 257u32 + (u32)r.second * 65537u32 + r.last;
}
global u32 x_short(struct short_record r) {
    return (u32)r.first * 65537u32 + (u32)r.second * 257u32 + (u32)r.third;
}
global u32 x_nested(struct nested_record r) { return x_short(r.bytes) + (u32)r.half; }
global f64 x_double(i32 tag, f64 number) { return number * 2.0 + (f64)tag; }

// These forwarding functions also serve as instruction-sequence regressions.
global u32 send_words(u32 first, u32 second) {
    struct word_record r = { first, second };
    return c_words(r);
}
global f32 send_singles(f32 first, f32 second) {
    struct float_record r = { first * 2.0f32, second };
    return c_singles(3i32, r);
}
global u32 send_bytes(u16 half, u8 byte, u32 last) {
    struct byte_record r = { half, byte, byte, last + 1u32 };
    return c_bytes(r);
}
global u32 send_short(u8 first, u8 second, u8 third) {
    struct short_record r = { first, second, third };
    return c_short(r);
}
global u32 send_nested(u8 first, u8 second, u8 third, u16 half) {
    struct nested_record r = { { first, second, third }, half };
    return c_nested(r);
}
global u32 send_addressed(u32 first, u32 second) {
    struct word_record r = { first, second };
    c_touch(&r);
    return c_words(r);
}
global u32 send_memory(const struct word_record *r) { return c_words(*r); }
global f64 send_double(i32 tag, f64 number) { return c_double(tag, number * 2.0); }

global u32 x_partial(i32 a, i32 b, i32 c, struct word_record r) {
    return (u32)(a + b + c) + r.first * 3u32 + r.second;
}
global u64 x_partial_wide(i32 a, i32 b, i32 c, i32 d, i32 e, i32 f, i32 g, struct wide_record r) {
    return (u64)(a + b + c + d + e + f + g) + r.first * 3u64 + r.second;
}
global u32 send_volatile(u32 first, u32 second) {
    struct volatile_record r = { first, second };
    return c_volatile(r);
}
global u32 send_partial(u32 first, u32 second) {
    struct word_record r = { first, second };
    return c_partial(11i32, 13i32, 17i32, r);
}
global u64 send_partial_wide(u64 first, u64 second) {
    struct wide_record r = { first, second };
    return c_partial_wide(1i32, 2i32, 3i32, 4i32, 5i32, 6i32, 7i32, r);
}

[[noinline]] global u32 send_stored(u32 index, u32 value) {
    struct stored_words r = { { 0u32, 0u32, 0u32, 0u32 } };
    r.words[index & 3u32] = value;
    return c_stored(r, c_tag(value));
}

global u32 test_entry() {
    const u32 s = transport_seed;
    if (send_words(s, s + 7u32) != (s ^ ((s + 7u32) * 3u32))) return 1u32;
    if (send_singles(-2.5f32, 7.25f32) != 5.25f32) return 2u32;
    const u16 h = (u16)s;
    const u8 b = (u8)(s >> 16u32);
    if (send_bytes(h, b, s) != (u32)h + (u32)b * 65794u32 + s + 1u32) return 3u32;
    if (send_short((u8)s, b, (u8)(s >> 8u32)) !=
        (u32)(u8)s * 65537u32 + (u32)b * 257u32 + (u32)(u8)(s >> 8u32)) return 4u32;
    if (send_nested((u8)s, b, 3u8, h) !=
        (u32)(u8)s * 65537u32 + (u32)b * 257u32 + 3u32 + (u32)h) return 5u32;
    if (send_addressed(s, 9u32) != ((s + 1u32) ^ 27u32)) return 6u32;
    struct word_record r = { s, 11u32 };
    if (send_memory(&r) != (s ^ 33u32)) return 7u32;
    union double_view d;
    d.bits = 0xc004000080000001u64;
    if (send_double(7i32, d.number) != d.number * 2.0 + 7.0) return 8u32;
    if (send_volatile(s, 7u32) != (s ^ 7u32)) return 12u32;
    if (send_partial(s, s + 7u32) != 41u32 + s * 3u32 + s + 7u32) return 10u32;
    if (send_partial_wide((u64)s << 32u32, (u64)s + 1u64) !=
        28u64 + ((u64)s << 32u32) * 3u64 + (u64)s + 1u64) return 11u32;
    if (send_stored(1u32, s) != s * 5u32 + (s ^ 0x12345678u32)) return 13u32;
    if (send_stored(3u32, s) != s * 11u32 + (s ^ 0x12345678u32)) return 14u32;
    struct hidden_record hidden = c_hidden(137u32);
    if (hidden.first != 140u32 || hidden.weight != 136.5 ||
        hidden.last != (137u32 ^ 0xcf03u32) || hidden.tail[0] != 1u8 || hidden.tail[4] != 9u8)
        return 15u32;
    if (c_varargs(2.25, (f32)3.5, 23i32, -7.25) != 1u32) return 16u32;
    if (c_transport_calls() != 0u32) return 9u32;
    return 0u32;
}
