// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Bit-field layout against the GCC unit bit_field_layout.c: the records'
// sizes, alignments, and member offsets match GCC's, GCC's writes of every
// bit-field read back in Cross, and Cross's writes read back in GCC's code.
// Fields of different types share a unit of their size while they fit
// without crossing a naturally aligned unit of their own type, and the next
// member starts at the next byte that its alignment allows.

struct mixed { i32 a : 8; u32 b : 8; };
struct byte_after { u32 a : 6; u32 b : 2; u8 c; };
struct narrow_type { i32 a : 24; u8 b : 8; };
struct command { i32 op : 8; u32 arg : 8; u32 length : 16; u32 target; };
struct crossing { u32 a : 20; u32 b : 20; };
struct shorts { u16 a : 9; u16 b : 9; u8 c; };
struct zero_word { u32 a : 3; u32 : 0; u32 b : 3; };
struct zero_byte { u8 a : 3; u8 : 0; u8 b : 3; };
struct wide { u64 a : 40; u32 b : 20; };
struct flags { bool on : 1; i8 s : 5; u8 u : 2; };
struct char_first { i8 a; u32 b : 12; i16 c; };

global u32 c_facts(in u32 k);
global void c_fill(in struct mixed *m, in struct byte_after *ba, in struct narrow_type *nt,
                   in struct command *cm, in struct crossing *cr, in struct shorts *sh,
                   in struct zero_word *zw, in struct zero_byte *zb, in struct wide *w,
                   in struct flags *f, in struct char_first *cf);
global u32 c_check(in const struct mixed *m, in const struct byte_after *ba,
                   in const struct narrow_type *nt, in const struct command *cm,
                   in const struct crossing *cr, in const struct shorts *sh,
                   in const struct zero_word *zw, in const struct zero_byte *zb,
                   in const struct wide *w, in const struct flags *f,
                   in const struct char_first *cf);

global const u32 facts[] = {
    (u32)sizeof(struct mixed), (u32)$::alignof(struct mixed),
    (u32)sizeof(struct byte_after), (u32)$::offsetof(struct byte_after, c),
    (u32)sizeof(struct narrow_type), (u32)$::alignof(struct narrow_type),
    (u32)sizeof(struct command), (u32)$::offsetof(struct command, target),
    (u32)sizeof(struct crossing),
    (u32)sizeof(struct shorts), (u32)$::offsetof(struct shorts, c),
    (u32)sizeof(struct zero_word),
    (u32)sizeof(struct zero_byte),
    (u32)sizeof(struct wide), (u32)$::alignof(struct wide),
    (u32)sizeof(struct flags),
    (u32)sizeof(struct char_first), (u32)$::offsetof(struct char_first, c),
};

global struct mixed m;
global struct byte_after ba;
global struct narrow_type nt;
global struct command cm;
global struct crossing cr;
global struct shorts sh;
global struct zero_word zw;
global struct zero_byte zb;
global struct wide w;
global struct flags f;
global struct char_first cf;

global u32 test_entry() {
    for (u32 k = 0u32; k < (u32)(sizeof(facts) / sizeof(facts[0])); ++k) {
        if (c_facts(k) != facts[k]) return 100u32 + k;
    }
    c_fill(&m, &ba, &nt, &cm, &cr, &sh, &zw, &zb, &w, &f, &cf);
    if (m.a != -3i32 || m.b != 0xa5u32) return 1u32;
    if (ba.a != 0x2du32 || ba.b != 2u32 || ba.c != 0x77u8) return 2u32;
    if (nt.a != -0x123456i32 || nt.b != 0xc3u8) return 3u32;
    if (cm.op != -2i32 || cm.arg != 0x81u32 || cm.length != 0xbeefu32 || cm.target != 0x80123456u32) return 4u32;
    if (cr.a != 0xabcdeu32 || cr.b != 0x13579u32) return 5u32;
    if (sh.a != 0x1a5u16 || sh.b != 0x0f3u16 || sh.c != 0x5eu8) return 6u32;
    if (zw.a != 5u32 || zw.b != 6u32) return 7u32;
    if (zb.a != 3u8 || zb.b != 4u8) return 8u32;
    if (w.a != 0xfedcba9876u64 || w.b != 0x2468au32) return 9u32;
    if (!f.on || f.s != -9i8 || f.u != 2u8) return 10u32;
    if (cf.a != (i8)'x' || cf.b != 0x9abu32 || cf.c != -1234i16) return 11u32;
    m.a = 7i32; m.b = 0x3cu32;
    ba.a = 0x11u32; ba.b = 1u32; ba.c = 0x88u8;
    nt.a = 0x7654i32; nt.b = 0x1eu8;
    cm.op = 9i32; cm.arg = 0x7eu32; cm.length = 0x1234u32; cm.target = 0x7fedcba9u32;
    cr.a = 0x12345u32; cr.b = 0xfedcbu32;
    sh.a = 0x0f0u16; sh.b = 0x1ffu16; sh.c = 0xa1u8;
    zw.a = 2u32; zw.b = 7u32;
    zb.a = 6u8; zb.b = 1u8;
    w.a = 0x123456789au64; w.b = 0xfffffu32;
    f.on = (bool)0u8; f.s = 15i8; f.u = 1u8;
    cf.a = (i8)'q'; cf.b = 0x123u32; cf.c = 4321i16;
    const u32 checked = c_check(&m, &ba, &nt, &cm, &cr, &sh, &zw, &zb, &w, &f, &cf);
    return checked == 0u32 ? 0u32 : 200u32 + checked;
}
