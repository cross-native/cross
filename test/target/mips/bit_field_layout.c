// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The GCC unit for bit_field_layout.x: the same records, their sizes,
// alignments, and member offsets, and functions that write and check their
// bit-fields, so that GCC and Cross agree on the layout of every field.

#include <stddef.h>

struct mixed { int a : 8; unsigned b : 8; };
struct byte_after { unsigned a : 6; unsigned b : 2; unsigned char c; };
struct narrow_type { int a : 24; unsigned char b : 8; };
struct command { int op : 8; unsigned arg : 8; unsigned length : 16; unsigned target; };
struct crossing { unsigned a : 20; unsigned b : 20; };
struct shorts { unsigned short a : 9; unsigned short b : 9; unsigned char c; };
struct zero_word { unsigned a : 3; unsigned : 0; unsigned b : 3; };
struct zero_byte { unsigned char a : 3; unsigned char : 0; unsigned char b : 3; };
struct wide { unsigned long long a : 40; unsigned b : 20; };
struct flags { _Bool on : 1; signed char s : 5; unsigned char u : 2; };
struct char_first { char a; unsigned b : 12; short c; };

unsigned c_facts(unsigned k) {
    static const unsigned facts[] = {
        sizeof(struct mixed), _Alignof(struct mixed),
        sizeof(struct byte_after), offsetof(struct byte_after, c),
        sizeof(struct narrow_type), _Alignof(struct narrow_type),
        sizeof(struct command), offsetof(struct command, target),
        sizeof(struct crossing),
        sizeof(struct shorts), offsetof(struct shorts, c),
        sizeof(struct zero_word),
        sizeof(struct zero_byte),
        sizeof(struct wide), _Alignof(struct wide),
        sizeof(struct flags),
        sizeof(struct char_first), offsetof(struct char_first, c),
    };
    return k < sizeof facts / sizeof facts[0] ? facts[k] : 0xffffffffu;
}

void c_fill(struct mixed *m, struct byte_after *ba, struct narrow_type *nt, struct command *cm,
            struct crossing *cr, struct shorts *sh, struct zero_word *zw, struct zero_byte *zb,
            struct wide *w, struct flags *f, struct char_first *cf) {
    m->a = -3; m->b = 0xa5;
    ba->a = 0x2d; ba->b = 2; ba->c = 0x77;
    nt->a = -0x123456; nt->b = 0xc3;
    cm->op = -2; cm->arg = 0x81; cm->length = 0xbeef; cm->target = 0x80123456u;
    cr->a = 0xabcde; cr->b = 0x13579;
    sh->a = 0x1a5; sh->b = 0x0f3; sh->c = 0x5e;
    zw->a = 5; zw->b = 6;
    zb->a = 3; zb->b = 4;
    w->a = 0xfedcba9876ull; w->b = 0x2468a;
    f->on = 1; f->s = -9; f->u = 2;
    cf->a = 'x'; cf->b = 0x9ab; cf->c = -1234;
}

unsigned c_check(const struct mixed *m, const struct byte_after *ba, const struct narrow_type *nt,
                 const struct command *cm, const struct crossing *cr, const struct shorts *sh,
                 const struct zero_word *zw, const struct zero_byte *zb, const struct wide *w,
                 const struct flags *f, const struct char_first *cf) {
    if (m->a != 7 || m->b != 0x3c) return 1;
    if (ba->a != 0x11 || ba->b != 1 || ba->c != 0x88) return 2;
    if (nt->a != 0x7654 || nt->b != 0x1e) return 3;
    if (cm->op != 9 || cm->arg != 0x7e || cm->length != 0x1234 || cm->target != 0x7fedcba9u) return 4;
    if (cr->a != 0x12345 || cr->b != 0xfedcb) return 5;
    if (sh->a != 0x0f0 || sh->b != 0x1ff || sh->c != 0xa1) return 6;
    if (zw->a != 2 || zw->b != 7) return 7;
    if (zb->a != 6 || zb->b != 1) return 8;
    if (w->a != 0x123456789aull || w->b != 0xfffff) return 9;
    if (f->on != 0 || f->s != 15 || f->u != 1) return 10;
    if (cf->a != 'q' || cf->b != 0x123 || cf->c != 4321) return 11;
    return 0;
}
