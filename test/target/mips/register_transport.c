// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct word_record { unsigned first, second; };
struct stored_words { unsigned words[4]; };
struct float_record { float first, second; };
struct byte_record { unsigned short half; unsigned char first, second; unsigned last; };
struct short_record { unsigned char first, second, third; };
struct nested_record { struct short_record bytes; unsigned short half; };
struct volatile_record { volatile unsigned first; unsigned second; };
struct wide_record { unsigned long long first, second; };
union double_view { double number; unsigned long long bits; };

unsigned c_tag(unsigned value) { return value ^ 0x12345678u; }
unsigned c_stored(struct stored_words r, unsigned tag) {
    return r.words[0] * 3u + r.words[1] * 5u + r.words[2] * 7u + r.words[3] * 11u + tag;
}
unsigned c_words(struct word_record r) { return r.first ^ (r.second * 3u); }
float c_singles(int tag, struct float_record r) { return r.first + r.second + tag; }
unsigned c_bytes(struct byte_record r) {
    return r.half + r.first * 257u + r.second * 65537u + r.last;
}
unsigned c_short(struct short_record r) { return r.first * 65537u + r.second * 257u + r.third; }
unsigned c_nested(struct nested_record r) { return c_short(r.bytes) + r.half; }
double c_double(int tag, double number) { return number + tag; }
void c_touch(struct word_record *r) { ++r->first; }

unsigned x_words(struct word_record r);
float x_singles(int tag, struct float_record r);
unsigned x_bytes(struct byte_record r);
unsigned x_short(struct short_record r);
unsigned x_nested(struct nested_record r);
double x_double(int tag, double number);
extern unsigned transport_seed;

unsigned c_volatile(struct volatile_record r) { return r.first ^ r.second; }
unsigned c_partial(int a, int b, int c, struct word_record r) {
    return (unsigned)(a + b + c) + r.first * 3u + r.second;
}
unsigned long long c_partial_wide(int a, int b, int c, int d, int e, int f, int g, struct wide_record r) {
    return (unsigned long long)(a + b + c + d + e + f + g) + r.first * 3ull + r.second;
}
unsigned x_partial(int a, int b, int c, struct word_record r);
unsigned long long x_partial_wide(int a, int b, int c, int d, int e, int f, int g, struct wide_record r);

unsigned c_transport_calls(void) {
    unsigned s = transport_seed;
    struct word_record words = { s, s + 3u };
    if (x_words(words) != (s ^ ((s + 3u) * 3u))) return 1;
    struct float_record singles = { -2.5f, 7.25f };
    if (x_singles(3, singles) != 5.25f) return 2;
    struct byte_record bytes = { (unsigned short)s, (unsigned char)(s >> 16), 231, s + 1u };
    if (x_bytes(bytes) != c_bytes(bytes)) return 3;
    struct short_record tiny = { (unsigned char)s, (unsigned char)(s >> 8), 173 };
    if (x_short(tiny) != c_short(tiny)) return 4;
    struct nested_record nested = { tiny, (unsigned short)(s >> 8) };
    if (x_nested(nested) != c_nested(nested)) return 5;
    union double_view d;
    d.bits = 0xc004000080000001ull;
    if (x_double(3, d.number) != d.number * 2.0 + 3.0) return 6;
    if (x_partial(11, 13, 17, words) != c_partial(11, 13, 17, words)) return 7;
    struct wide_record wide = { (unsigned long long)s << 32, (unsigned long long)s + 1ull };
    if (x_partial_wide(1, 2, 3, 4, 5, 6, 7, wide) != c_partial_wide(1, 2, 3, 4, 5, 6, 7, wide)) return 8;
    return 0;
}
