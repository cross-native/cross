// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Where structures place unnamed, zero-width, and packed bit-fields, against
// the C unit bit_field_rules.c: sizes, alignments, and offsets agree, and each
// side reads the fields and the bytes that the other writes. EXPECT selects
// the numbers of one set of rules: 1 System V, 2 AAPCS64, 3 Microsoft. C
// compilers disagree about packed fields under the last, so UNPACKED drops
// those from the comparison.

#ifdef UNPACKED
#define PACKED [[aligned(1)]]
#define PACKED_FIELD
#define PACKED_WORDS [[aligned(4)]]
#else
#define PACKED [[packed]]
#define PACKED_FIELD [[packed]]
#define PACKED_WORDS [[packed, aligned(4)]]
#endif

struct unnamed { u8 a; u32 : 5; u8 b; };
struct unnamed_end { u8 a; u64 : 3; };
struct zero_width { u8 a; u32 : 0; u8 b; };
struct typed { u8 a; u32 n : 5; u8 b; };
struct types { u16 a : 3; u32 b : 4; u8 c : 2; u32 : 0; i32 d : 7; };
struct bits PACKED { u8 a; u32 n : 5; i32 m : 30; u16 k : 9; i64 w : 45; u8 b; };
struct member { u8 a; PACKED_FIELD u32 n : 5; u32 m : 4; u8 b; };
struct packed_zero PACKED { u8 a; u32 n : 3; u32 : 0; u8 b; };
struct across PACKED { u8 a : 3; u64 b : 64; i32 c : 21; u8 d : 5; };
struct spread PACKED_WORDS { u32 a : 7; u32 b : 32; u32 c : 25; };
union either PACKED { u32 a : 11; u8 b; };
struct slim { u8 first; union either middle; u8 last; };
struct beside { struct slim value; u8 after[4]; };
struct all {
    struct unnamed unnamed; struct unnamed_end unnamed_end; struct zero_width zero_width;
    struct typed typed; struct types types; struct bits bits; struct member member;
    struct packed_zero packed_zero; struct across across; struct spread spread; union either either;
};

#define FACTS(type) (u32)sizeof(type), (u32)$::alignof(type)
global const u32 facts[] = {
    FACTS(struct unnamed), (u32)$::offsetof(struct unnamed, b), FACTS(struct unnamed_end),
    FACTS(struct zero_width), (u32)$::offsetof(struct zero_width, b),
    FACTS(struct typed), (u32)$::offsetof(struct typed, b), FACTS(struct types),
    FACTS(struct bits), (u32)$::offsetof(struct bits, b), FACTS(struct member), (u32)$::offsetof(struct member, b),
    FACTS(struct packed_zero), (u32)$::offsetof(struct packed_zero, b),
    FACTS(struct across), FACTS(struct spread), (u32)sizeof(union either),
};

// A constant that needs only an alignment does not wait for the layout.
enum queried {
    q_unnamed = (i32)$::alignof(struct unnamed), q_unnamed_end = (i32)$::alignof(struct unnamed_end),
    q_zero_width = (i32)$::alignof(struct zero_width), q_typed = (i32)$::alignof(struct typed),
    q_types = (i32)$::alignof(struct types), q_bits = (i32)$::alignof(struct bits),
    q_member = (i32)$::alignof(struct member), q_packed_zero = (i32)$::alignof(struct packed_zero),
    q_across = (i32)$::alignof(struct across), q_spread = (i32)$::alignof(struct spread),
};
$::static_assert(q_unnamed == facts[1] && q_unnamed_end == facts[4] && q_zero_width == facts[6], "unnamed fields");
$::static_assert(q_typed == facts[9] && q_types == facts[12] && q_bits == facts[14], "named fields");
$::static_assert(q_member == facts[17] && q_packed_zero == facts[20] && q_across == facts[23] && q_spread == facts[25],
                 "packed fields");

#ifdef EXPECT
#if EXPECT == 1
static const u32 expected[] = { 3, 1, 2, 2, 1, 5, 1, 4, 4, 4, 2, 8, 4, 14, 1, 13, 4, 4, 3, 5, 1, 4, 12, 1, 8, 4, 2 };
#elif EXPECT == 2
static const u32 expected[] = { 4, 4, 2, 8, 8, 8, 4, 4, 4, 4, 2, 8, 4, 14, 1, 13, 4, 4, 3, 8, 4, 4, 12, 1, 8, 4, 2 };
#else
static const u32 expected[] = { 12, 4, 8, 16, 8, 2, 1, 1, 12, 4, 8, 16, 4, 20, 1, 19, 8, 4, 5, 6, 1, 5, 14, 1, 12, 4, 4 };
#endif
$::static_assert(sizeof(expected) == sizeof(facts), "one number for each fact");
static bool agree() {
    for (u32 k = 0; k < sizeof(facts) / sizeof(facts[0]); ++k)
        if (facts[k] != expected[k]) return (bool)0;
    return (bool)1;
}
$::static_assert(agree(), "the rules give other numbers");
#endif

global u32 c_facts(u32 k);
global void c_fill(struct all *p);
global u32 c_check(const struct all *p);
global struct bits c_turn(struct bits v);
global union either c_other(union either v);

global struct all object;
global struct all mirror;
global const struct bits image = { .a = 9, .n = 21, .m = -345678901, .k = 0x155, .w = -9876543210123i64, .b = 0xc7 };
global const struct across crossing = { .a = 5, .b = 0xfedcba9876543210u64, .c = -654321, .d = 19 };

static bool same_bytes(const void *a, const void *b, uptr count) {
    const u8 *x = (const u8 *)a;
    const u8 *y = (const u8 *)b;
    for (uptr i = 0; i < count; ++i)
        if (x[i] != y[i]) return (bool)0;
    return (bool)1;
}

static void fill(struct all *p) {
    p->unnamed.a = 1; p->unnamed.b = 2; p->unnamed_end.a = 3; p->zero_width.a = 4; p->zero_width.b = 5;
    p->typed.a = 6; p->typed.n = 27; p->typed.b = 7;
    p->types.a = 5; p->types.b = 9; p->types.c = 2; p->types.d = -33;
    p->bits = image;
    p->member.a = 8; p->member.n = 19; p->member.m = 6; p->member.b = 9;
    p->packed_zero.a = 10; p->packed_zero.n = 5; p->packed_zero.b = 11;
    p->across.a = crossing.a; p->across.b = crossing.b; p->across.c = crossing.c; p->across.d = crossing.d;
    p->spread.a = 99; p->spread.b = 0xdeadbeef; p->spread.c = 0x1234567; p->either.a = 0x5a3;
}

// Each field reads, changes, and keeps its neighbors, also at translation time.
static u32 changes() {
    struct bits v = image;
    v.n += 9; v.m ^= 0x155aa; v.k--; v.w += 5; ++v.b;
    if (v.a != 9 || v.n != 30 || v.m != (-345678901 ^ 0x155aa) || v.k != 0x154 || v.w != -9876543210118i64 || v.b != 0xc8) return 1;
    struct across c = { };
    c.b = ~crossing.b; c.d = 31; c.a = 7;
    if (c.a != 7 || c.b != ~crossing.b || c.c != 0 || c.d != 31) return 2;
    c.b = 0; c.c = -1;
    if (c.a != 7 || c.b != 0 || c.c != -1 || c.d != 31) return 3;
    struct spread s = { .b = 0xffffffff };
    s.a = 0x55; s.c = 0x1ffffff; s.b = 0;
    if (s.a != 0x55 || s.b != 0 || s.c != 0x1ffffff) return 4;
    // The union that is copied with its structure takes no byte beside it.
    const struct slim from[2] = { { 3, { .a = 0x2a5 }, 4 }, { 5, { .a = 0x7ff }, 6 } };
    const struct beside to = { .after = { 1, 2, 3, 7 }, .value = from[0], .value.last = 9 };
    return to.value.first != 3 || to.value.middle.a != 0x2a5 || to.value.last != 9 || to.after[0] != 1 ||
           to.after[1] != 2 || to.after[2] != 3 || to.after[3] != 7 ? 5 : 0;
}
global const u32 evaluated = changes();

global u32 test_entry() {
    for (u32 k = 0; k < sizeof(facts) / sizeof(facts[0]); ++k)
        if (c_facts(k) != facts[k]) return 100 + k;
    c_fill(&object);
    fill(&mirror);
    if (!same_bytes(&object, &mirror, sizeof(struct all))) return 1;
    if (object.bits.n != 21 || object.bits.m != -345678901 || object.bits.k != 0x155 ||
        object.bits.w != -9876543210123i64 || object.across.b != crossing.b || object.across.c != -654321 ||
        object.spread.b != 0xdeadbeef || object.types.d != -33 || object.either.a != 0x5a3) return 2;
    if (!same_bytes(&object.bits, &image, sizeof(struct bits))) return 3;
    if (!same_bytes(&object.across, &crossing, sizeof(struct across))) return 4;
    const u32 checked = c_check(&mirror);
    if (checked != 0) return 10 + checked;
    const struct bits turned = c_turn(image);
    if (turned.a != 10 || turned.n != 10 || turned.m != 345678900 || turned.k != 0xaa || turned.b != 0xc6) return 5;
    const union either other = c_other(object.either);
    if (other.a != 0x25c) return 6;
    if (evaluated != 0 || changes() != 0) return 7;
    return 0;
}

global u32 test_main() { return test_entry(); }
