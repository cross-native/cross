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

struct mixed_record { unsigned tag; double weight; };
struct odd_record { unsigned char data[5]; };

unsigned c_stack_record(unsigned a, unsigned b, unsigned c, unsigned d,
                        unsigned e, unsigned f, unsigned g, unsigned h,
                        struct mixed_record m, struct odd_record tail) {
    return a+b+c+d+e+f+g+h + m.tag + (unsigned)(m.weight * 4.0) +
           tail.data[0] * 257u + tail.data[2] * 17u + tail.data[4];
}
unsigned x_stack_record(unsigned, unsigned, unsigned, unsigned, unsigned,
                        unsigned, unsigned, unsigned, struct mixed_record, struct odd_record);
unsigned x_relay_record(struct mixed_record, struct odd_record);

struct hidden_record { unsigned first; double weight; unsigned last; unsigned char tail[5]; };
struct hidden_record x_hidden(unsigned);
struct hidden_record x_forward_hidden(unsigned);
struct hidden_record c_hidden(unsigned v) {
    struct hidden_record r = {v + 3, v - 0.5, v ^ 0xcf03u, {1,3,5,7,9}};
    return r;
}

unsigned x_varargs(double, ...);
unsigned c_walk_varargs(void *cursor) {
    __builtin_va_list ap = cursor;
    return __builtin_va_arg(ap, double) == 3.5 && __builtin_va_arg(ap, int) == 23 &&
           __builtin_va_arg(ap, double) == -7.25;
}
unsigned c_varargs(double first, ...) {
    __builtin_va_list ap;
    __builtin_va_start(ap, first);
    unsigned ok = first == 2.25 && c_walk_varargs(ap);
    __builtin_va_end(ap);
    return ok;
}

unsigned c_transport_calls(void) {
    if (!x_varargs(2.25, 3.5, 23, -7.25)) return 13;
    struct hidden_record direct = x_hidden(19), forwarded = x_forward_hidden(43);
    if (direct.first != 30 || direct.weight != 19.25 || direct.last != (19u ^ 0x3507u) ||
        direct.tail[0] != 9 || direct.tail[4] != 1) return 11;
    if (forwarded.first != 46 || forwarded.weight != 42.5 || forwarded.last != (43u ^ 0xcf03u) ||
        forwarded.tail[0] != 1 || forwarded.tail[4] != 9) return 12;
    unsigned s = transport_seed;
    struct mixed_record mixed = { s, 5.25 };
    struct odd_record odd = { { 231, 92, 137, 15, 189 } };
    unsigned expected = 36u + s + 21u + 231u*257u + 137u*17u + 189u;
    if (x_stack_record(1,2,3,4,5,6,7,8,mixed,odd) != expected ||
        x_relay_record(mixed,odd) != expected) return 9;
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
