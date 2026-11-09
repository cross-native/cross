// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct byte_record { unsigned char first, second, third; };
struct byte_record c_make_three(unsigned char first, unsigned char second, unsigned char third) {
    struct byte_record r = { first, second, third };
    return r;
}
struct byte_record x_make_three(unsigned char first, unsigned char second, unsigned char third);
unsigned c_three(struct byte_record r) {
    return ((unsigned)r.first << 16) | ((unsigned)r.second << 8) | r.third;
}
void c_touch_three(struct byte_record *r) { ++r->third; }
unsigned x_three(struct byte_record r);
unsigned x_addressed_three(struct byte_record r);
extern unsigned byte_seed;
unsigned c_three_calls(void) {
    unsigned s = byte_seed;
    struct byte_record r = { (unsigned char)s, (unsigned char)(s >> 8), (unsigned char)(s >> 16) };
    if (x_three(r) != c_three(r)) return 4;
    if (x_addressed_three(r) != c_three(r) + 1u) return 5;
    struct byte_record result = x_make_three(r.first, r.second, r.third);
    if (c_three(result) != c_three(r)) return 7;
    return 0;
}
