// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct near { u32 head; u32 words[16]; f64 reals[8]; u8 bytes[8]; };
struct far { u32 head[100]; u32 words[16]; };

global u32 load_word(in struct near *p, in u64 i) { return p->words[i]; }
global f64 load_real(in struct near *p, in u64 i) { return p->reals[i]; }
global u32 load_byte(in struct near *p, in u64 i) { return p->bytes[i]; }
global void store_word(in struct near *p, in u64 i, in u32 v) { p->words[i] = v; }
global void store_real(in struct near *p, in u64 i, in f64 v) { p->reals[i] = v; }
global u32 load_two(in struct near *p, in u64 i) { return p->words[i] * 3 + p->words[i + 1]; }
global u32 load_far(in struct far *p, in u64 i) { return p->words[i]; }
global u32 load_before(in u32 *p, in u64 i) { return (p - 7)[i]; }

// Three longer displacements take more bytes than one addition.
global u32 many_far(in struct far *p, in u64 i, in u64 j, in u64 k) {
    return p->words[i] + p->words[j] * 3 + p->words[k] * 5;
}
// The sum of both offsets does not fit a displacement.
global u32 beyond(in u8 *p, in u64 i) { return (p + 0x7ffffff0)[i + 0x20]; }
// The address itself is a result too.
global u32 address_kept(in struct near *p, in u64 i, out u32 *first) {
    first = p->words;
    return p->words[i];
}

global i32 test_entry() {
    struct near a = { .words = { 1, 2, 3 }, .bytes = { [7] = 9 } };
    a.words[15] = 40;
    store_word(&a, 14, 30);
    store_real(&a, 7, 2.5);
    if (load_word(&a, 14) != 30 || load_word(&a, 0) != 1) return 1;
    if (load_real(&a, 7) != 2.5 || load_byte(&a, 7) != 9) return 2;
    if (load_two(&a, 14) != 130) return 3;
    struct far b = { .words = { 1, 2, 3 } };
    if (load_far(&b, 2) != 3 || many_far(&b, 0, 1, 2) != 22) return 4;
    if (load_before(&a.words[9], 0) != 3) return 5;
    u32 *first;
    if (address_kept(&a, 1, first) != 2 || first != a.words) return 6;
    return 0;
}
