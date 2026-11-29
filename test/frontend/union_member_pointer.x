// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct record_a { u32 first; };
struct record_b { u32 first; };
union cell {
    f32 real;
    u32 bits;
    i32 signed_bits;
    u8 byte;
    struct record_a a;
    struct record_b b;
};
struct box { union cell values[2]; };
global const union cell image = { .bits = 41u32 };
typedef u32 alias_u32 [[may_alias]];
static u32 through(in const u32 *p) { return *p; }

static void choose_real(out union cell result) { result.real = 1.0f32; }

static u32 check() {
    struct box box = { .values[1].bits = 17u32 };
    struct box copy = box;
    if (through(&copy.values[1].bits) != 17u32) return 1u32;
    union cell c;
    u32 *p = &c.bits;
    c.real = 1.0f32;
#ifdef INACTIVE_COPYOUT
    c.bits = 13u32;
    choose_real(c);
    return through(p);
#elif defined(INACTIVE)
    return through(p);
#elif defined(INACTIVE_RECORD)
    c.a.first = 11u32;
    struct record_b *q = &c.b;
    return q->first;
#elif defined(INACTIVE_COPY)
    return (u32)*(&copy.values[1].real);
#else
    c.bits = 13u32;
    choose_real(c);
    if (*(&c.real) != 1.0f32) return 9u32;
    union cell *owner = &c;
    if (owner->bits != 0x3f800000u32) return 2u32;
    if (*(alias_u32 *)(void *)&c.real != 0x3f800000u32) return 5u32;
    // All four representation bytes are the same in either byte order.
    c.bits = 0x12121212u32;
    if (*(&c.byte) != 0x12u8) return 6u32;
    if (*(&image.bits) != 41u32) return 7u32;
    c.a.first = 29u32;
    struct record_b snapshot = c.b;
    c.b = snapshot;
    struct record_b *selected = &c.b;
    if (selected->first != 29u32) return 8u32;
    *p = 23u32;
    if (*(&c.signed_bits) != 23i32) return 3u32;
    return through(p) == 23u32 ? 0u32 : 4u32;
#endif
}
$::static_assert(check() == 0u32, "union member pointer");
