// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The C unit for bit_field_rules.x, also valid C++: the same structures, their
// sizes, alignments, and offsets, and functions that write and check their
// fields. The C compiler takes the rules of the platform or -mms-bitfields.

#include <stddef.h>

#ifdef __cplusplus
#define C_UNIT extern "C"
#define ALIGNOF alignof
#else
#define C_UNIT
#define ALIGNOF _Alignof
#endif
#ifdef UNPACKED
#define PACKED
#define PACKED_WORDS __attribute__((aligned(4)))
#else
#define PACKED __attribute__((packed))
#define PACKED_WORDS __attribute__((packed, aligned(4)))
#endif

struct unnamed { unsigned char a; unsigned : 5; unsigned char b; };
struct unnamed_end { unsigned char a; unsigned long long : 3; };
struct zero_width { unsigned char a; unsigned : 0; unsigned char b; };
struct typed { unsigned char a; unsigned n : 5; unsigned char b; };
struct types { unsigned short a : 3; unsigned b : 4; unsigned char c : 2; unsigned : 0; int d : 7; };
struct bits { unsigned char a; unsigned n : 5; int m : 30; unsigned short k : 9; long long w : 45; unsigned char b; } PACKED;
struct member { unsigned char a; unsigned n : 5 PACKED; unsigned m : 4; unsigned char b; };
struct packed_zero { unsigned char a; unsigned n : 3; unsigned : 0; unsigned char b; } PACKED;
struct across { unsigned char a : 3; unsigned long long b : 64; int c : 21; unsigned char d : 5; } PACKED;
struct spread { unsigned a : 7; unsigned b : 32; unsigned c : 25; } PACKED_WORDS;
union either { unsigned a : 11; unsigned char b; } PACKED;
struct all {
    struct unnamed unnamed_; struct unnamed_end unnamed_end_; struct zero_width zero_width_;
    struct typed typed_; struct types types_; struct bits bits_; struct member member_;
    struct packed_zero packed_zero_; struct across across_; struct spread spread_; union either either_;
};

#define FACTS(type) (unsigned)sizeof(type), (unsigned)ALIGNOF(type)
static const unsigned c_numbers[] = {
    FACTS(struct unnamed), (unsigned)offsetof(struct unnamed, b), FACTS(struct unnamed_end),
    FACTS(struct zero_width), (unsigned)offsetof(struct zero_width, b),
    FACTS(struct typed), (unsigned)offsetof(struct typed, b), FACTS(struct types),
    FACTS(struct bits), (unsigned)offsetof(struct bits, b), FACTS(struct member), (unsigned)offsetof(struct member, b),
    FACTS(struct packed_zero), (unsigned)offsetof(struct packed_zero, b),
    FACTS(struct across), FACTS(struct spread), (unsigned)sizeof(union either),
};

C_UNIT unsigned c_facts(unsigned k) {
    return k < sizeof c_numbers / sizeof c_numbers[0] ? c_numbers[k] : 0xffffffffu;
}

C_UNIT void c_fill(struct all *p) {
    p->unnamed_.a = 1; p->unnamed_.b = 2; p->unnamed_end_.a = 3; p->zero_width_.a = 4; p->zero_width_.b = 5;
    p->typed_.a = 6; p->typed_.n = 27; p->typed_.b = 7;
    p->types_.a = 5; p->types_.b = 9; p->types_.c = 2; p->types_.d = -33;
    p->bits_.a = 9; p->bits_.n = 21; p->bits_.m = -345678901; p->bits_.k = 0x155; p->bits_.w = -9876543210123ll; p->bits_.b = 0xc7;
    p->member_.a = 8; p->member_.n = 19; p->member_.m = 6; p->member_.b = 9;
    p->packed_zero_.a = 10; p->packed_zero_.n = 5; p->packed_zero_.b = 11;
    p->across_.a = 5; p->across_.b = 0xfedcba9876543210ull; p->across_.c = -654321; p->across_.d = 19;
    p->spread_.a = 99; p->spread_.b = 0xdeadbeef; p->spread_.c = 0x1234567; p->either_.a = 0x5a3;
}

C_UNIT unsigned c_check(const struct all *p) {
    if (p->unnamed_.a != 1 || p->unnamed_.b != 2 || p->unnamed_end_.a != 3 || p->zero_width_.a != 4 || p->zero_width_.b != 5) return 1;
    if (p->typed_.a != 6 || p->typed_.n != 27 || p->typed_.b != 7) return 2;
    if (p->types_.a != 5 || p->types_.b != 9 || p->types_.c != 2 || p->types_.d != -33) return 3;
    if (p->bits_.a != 9 || p->bits_.n != 21 || p->bits_.m != -345678901 || p->bits_.k != 0x155 ||
        p->bits_.w != -9876543210123ll || p->bits_.b != 0xc7) return 4;
    if (p->member_.a != 8 || p->member_.n != 19 || p->member_.m != 6 || p->member_.b != 9) return 5;
    if (p->packed_zero_.a != 10 || p->packed_zero_.n != 5 || p->packed_zero_.b != 11) return 6;
    if (p->across_.a != 5 || p->across_.b != 0xfedcba9876543210ull || p->across_.c != -654321 || p->across_.d != 19) return 7;
    if (p->spread_.a != 99 || p->spread_.b != 0xdeadbeef || p->spread_.c != 0x1234567) return 8;
    return p->either_.a != 0x5a3 ? 9 : 0;
}

C_UNIT struct bits c_turn(struct bits v) {
    v.a++; v.n = ~v.n; v.m = ~v.m; v.k >>= 1; v.b ^= 1;
    return v;
}

C_UNIT union either c_other(union either v) {
    v.a = ~v.a;
    return v;
}
