// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records that may share storage overlap only where one is a member or an
// array element of the other, at any depth, or both lie in members of one
// union, and an object that a definition names is no other object's
// subobject. With -fstrict-aliasing a load therefore keeps its value past
// stores whose bytes no such placement brings onto its own: the `*_apart`
// functions read their first load again after such stores. The `*_meet`
// functions store to bytes that a placement does reach, and test_entry
// passes them pointers that overlap there, so they must load again; so must
// accesses through a may_alias record, accesses at unknown offsets, and
// stores to fixed-address objects, which no definition names. Under
// -fno-strict-aliasing (NO_STRICT_ALIASING) the rules do not apply, and
// `unplaced` reads a record that overlaps another away from its members.
// test_entry returns zero when every result matches; AArch64 calls it
// through test_main.

// The specification's example.
struct v { i32 x; i32 y; };
struct w { struct v v; i32 z; };

[[noinline]] global i32 spec_apart(in struct v *p, in struct w *q) {
    const i32 first = p->y;
    q->z = 0;
    return first + p->y;
}

[[noinline]] global i32 spec_meet(in struct v *p, in struct w *q) {
    const i32 first = p->y;
    q->v.y = first + 1;
    return p->y;
}

// Records nested at several depths: a `pair` lies at offsets 4 and 20 of a
// `tower`, a `frame` at 0 and 16.
struct pair { i32 first; i32 second; };
struct frame { i32 tag; struct pair inner; i32 tail; };
struct tower { struct frame lower; struct frame upper; i32 depth; };

[[noinline]] global i32 nested_apart(in struct pair *p, in struct tower *t) {
    const i32 first = p->second;
    t->depth = first + 1;
    t->lower.tail = first + 2;
    t->upper.tag = first + 3;
    return first + p->second;
}

[[noinline]] global i32 nested_meet(in struct pair *p, in struct tower *t) {
    const i32 first = p->second;
    t->upper.inner.second = first + 5;
    return p->second;
}

[[noinline]] global i32 frame_meet(in struct pair *p, in struct frame *f) {
    const i32 first = p->first;
    f->inner.first = first + 6;
    return p->first;
}

// Member arrays of records: a `cell` lies at offsets 4, 12, and 20 of a
// `row`, and at those and 36, 44, and 52 of a `board`.
struct cell { i32 low; i32 high; };
struct row { i32 mark; struct cell cells[3]; i32 sum; };
struct board { struct row rows[2]; i32 moves; };

[[noinline]] global i32 array_apart(in struct cell *c, in struct board *b) {
    const i32 first = c->high;
    b->moves = first;
    b->rows[1].sum = first + 1;
    b->rows[0].mark = first + 2;
    b->rows[1].cells[2].low = first + 3;
    return first + c->high;
}

[[noinline]] global i32 array_meet(in struct cell *c, in struct board *b) {
    const i32 first = c->high;
    b->rows[1].cells[2].high = first + 4;
    return c->high;
}

[[noinline]] global i32 array_unknown(in struct cell *c, in struct row *r, in i32 i) {
    const i32 first = c->low;
    r->cells[i].low = first + 3;
    return c->low;
}

// A union holds both records, the `left` one four bytes after the `right`
// one: `right.d` and `left.a` are the same bytes.
struct left { i32 a; i32 b; };
struct right { i32 c; i32 d; };
struct shifted { i32 pad; struct left left; };
union overlay { struct right right; struct shifted shifted; };

[[noinline]] global i32 union_apart(in struct right *r, in struct left *l) {
    const i32 first = r->c;
    l->b = first + 1;
    return first + r->c;
}

[[noinline]] global i32 union_meet(in struct right *r, in struct left *l) {
    const i32 first = r->d;
    l->a = first + 4;
    return r->d;
}

// Accesses through a may_alias record may reach any bytes.
struct loose [[may_alias]] { i32 first; i32 second; };

[[noinline]] global i32 loose_meet(in struct loose *m, in struct tower *t) {
    const i32 first = m->second;
    t->depth = first + 2;
    return m->second;
}

// Defined objects: a record lies in one only where the defined object's
// type holds it, and a defined object lies in no other.
struct gauge { i32 count; i32 level; };
global struct frame framed;
global struct pair lone;
global i32 tally;

[[noinline]] global i32 defined_apart(in struct pair *p) {
    const i32 first = p->second;
    framed.tail = first + 1;
    framed.tag = first + 2;
    return first + p->second;
}

[[noinline]] global i32 defined_meet(in struct pair *p) {
    const i32 first = p->second;
    framed.inner.second = first + 6;
    return p->second;
}

[[noinline]] global i32 holder_apart(in struct frame *f) {
    const i32 first = f->inner.second;
    lone.second = first + 1;
    return first + f->inner.second;
}

[[noinline]] global i32 counter_apart(in struct gauge *g) {
    const i32 first = g->count;
    tally = first + 1;
    return first + g->count;
}

// A loop bound read through a pointer stays in a register across the
// stores to defined counters, made here and in a callee.
struct marks { u32 *flags; i32 count; };
global i32 noted;
global i32 calls;

[[noinline]] static void note(in i32 index) {
    calls = calls + index;
}

[[noinline]] global i32 count_marked(in struct marks *m, in u32 mask) {
    i32 hits = 0;
    for (i32 i = 0; i < m->count; i++) {
        if ((m->flags[i] & mask) == 0u32) continue;
        noted = noted + 1;
        note(i);
        hits++;
    }
    return hits;
}

// A callee's writes through pointers it loads keep the bytes of their
// records that they reach: its store to a `pair`'s first member does not
// change any pair's second one.
global struct pair *bumped;

[[noinline]] static void bump_first() {
    bumped->first = bumped->first + 1;
}

[[noinline]] global i32 call_apart(in struct pair *p) {
    const i32 first = p->second;
    bump_first();
    return first + p->second;
}

[[noinline]] global i32 call_meet(in struct pair *p) {
    const i32 first = p->first;
    bump_first();
    return first + p->first;
}

global struct pair *kept_pair;
global struct tower *kept_tower;

[[noinline]] global void keep(in struct pair *p) {
    kept_pair = p;
}

// A local whose address escapes is a defined object too: a pointer loaded
// after the escape may point into it, but no `tower` lies in a `pair`.
[[noinline]] global i32 local_apart() {
    struct pair local;
    local.first = 1;
    local.second = 2;
    keep(&local);
    const struct tower *t = kept_tower;
    const i32 first = t->depth;
    local.second = first;
    return first + t->depth + kept_pair->second;
}

[[noinline]] global i32 local_meet() {
    struct frame local;
    local.inner.second = 3;
    keep(&local.inner);
    const i32 first = kept_pair->second;
    local.inner.second = first + 4;
    return kept_pair->second;
}

// Plain byte arrays have declared types, including when held in a record.
global u8 bytes[16];
struct packet { i8 bytes[16]; };
global struct packet packet_bytes;

[[noinline]] global i32 bytes_apart(in struct pair *p) {
    const i32 first = p->first;
    bytes[0] = (u8)first;
    return first + p->first;
}

[[noinline]] global i32 packet_bytes_apart(in struct pair *p) {
    const i32 first = p->first;
    packet_bytes.bytes[0] = (i8)first;
    return first + p->first;
}

// A storage object can host records accessed through folded addresses and
// escaped pointers. Its byte accesses can reach those records too.
[[storage, aligned(8)]] static u8 arena[32];

[[noinline]] global i32 arena_meet(in struct pair *p) {
    struct pair *head = (struct pair *)&arena[8];
    head->second = 1;
    p->second = 2;
    return head->second;
}

[[noinline]] static void clear_arena() {
    for (u32 i = 0u32; i < 32u32; ++i) arena[i] = 0u8;
}

[[noinline]] global i32 arena_cleared(in struct pair *p) {
    p->first = 3;
    clear_arena();
    return p->first;
}

[[noinline]] global i32 buffer_meet() {
    [[storage, aligned(8)]] u8 buffer[16];
    struct pair *head = (struct pair *)&buffer[0];
    head->first = 4;
    keep(head);
    kept_pair->first = 5;
    return head->first;
}

u32 words[4];
global u32 words[4] [[storage]];

[[noinline]] global i32 words_meet(in struct pair *p) {
    struct pair *head = (struct pair *)&words[2];
    head->first = 6;
    p->first = 7;
    return head->first;
}

#if defined(FIXED_GAUGE)
// A fixed-address object is no defined object: it may lie in any record.
i32 fixed_level [[address(FIXED_GAUGE + 4)]];

[[noinline]] global i32 fixed_meet(in struct gauge *g) {
    const i32 first = g->level;
    fixed_level = first + 7;
    return g->level;
}
#endif

#if defined(NO_STRICT_ALIASING)
// A record overlapping another away from its members.
[[noinline]] global i32 unplaced(in struct pair *p, in struct tower *t) {
    const i32 first = p->second;
    t->depth = first + 8;
    return p->second;
}
#endif

global struct w spec_object;
global struct tower towered;
global struct board boards;
global union overlay overlaid;
global struct marks marked;
global u32 mark_flags[6];

global u32 test_entry() {
    spec_object.v.y = 5;
    if (spec_apart(&spec_object.v, &spec_object) != 10) return 1u32;
    if (spec_meet(&spec_object.v, &spec_object) != 6 || spec_object.v.y != 6) return 2u32;

    towered.upper.inner.second = 11;
    if (nested_apart(&towered.upper.inner, &towered) != 22 || towered.depth != 12 ||
        towered.lower.tail != 13 || towered.upper.tag != 14) {
        return 3u32;
    }
    if (nested_meet(&towered.upper.inner, &towered) != 16) return 4u32;
    towered.lower.inner.first = 20;
    if (frame_meet(&towered.lower.inner, &towered.lower) != 26) return 5u32;

    boards.rows[1].cells[2].high = 30;
    if (array_apart(&boards.rows[1].cells[2], &boards) != 60 || boards.moves != 30 ||
        boards.rows[1].sum != 31 || boards.rows[0].mark != 32 ||
        boards.rows[1].cells[2].low != 33) {
        return 6u32;
    }
    if (array_meet(&boards.rows[1].cells[2], &boards) != 34) return 7u32;
    boards.rows[0].cells[1].low = 40;
    if (array_unknown(&boards.rows[0].cells[1], &boards.rows[0], 1) != 43) return 8u32;

    overlaid.right.c = 50;
    overlaid.right.d = 51;
    if (union_apart(&overlaid.right, &overlaid.shifted.left) != 100 ||
        overlaid.shifted.left.b != 51) {
        return 9u32;
    }
    overlaid.right.d = 52;
    if (union_meet(&overlaid.right, &overlaid.shifted.left) != 56) return 10u32;

    // The may_alias record's second member is the tower's depth.
    towered.depth = 60;
    struct loose *beside = (struct loose *)((u8 *)&towered.depth - 4);
    if (loose_meet(beside, &towered) != 62) return 11u32;

    framed.inner.second = 70;
    if (defined_apart(&framed.inner) != 140 || framed.tail != 71) return 12u32;
    if (defined_meet(&framed.inner) != 76) return 13u32;
    struct frame other;
    other.inner.second = 80;
    if (holder_apart(&other) != 160 || lone.second != 81) return 14u32;
    struct gauge gauged;
    gauged.count = 90;
    if (counter_apart(&gauged) != 180 || tally != 91) return 15u32;

    for (u32 i = 0u32; i < 6u32; ++i) mark_flags[i] = i & 1u32;
    marked.count = 6;
    marked.flags = &mark_flags[0];
    if (count_marked(&marked, 1u32) != 3 || noted != 3 || calls != 9) return 16u32;

    lone.first = 1;
    lone.second = 2;
    bumped = &lone;
    if (call_apart(&lone) != 4 || lone.first != 2) return 21u32;
    if (call_meet(&lone) != 5 || lone.first != 3) return 22u32;

    towered.depth = 100;
    kept_tower = &towered;
    if (local_apart() != 300) return 17u32;
    if (local_meet() != 7) return 18u32;
    if (arena_meet((struct pair *)&arena[8]) != 2) return 23u32;
    if (arena_cleared((struct pair *)&arena[16]) != 0) return 24u32;
    if (buffer_meet() != 5) return 25u32;
    if (bytes_apart(&lone) != 6 || bytes[0] != 3u8) return 26u32;
    if (packet_bytes_apart(&lone) != 6 || packet_bytes.bytes[0] != 3i8) return 27u32;
    if (words_meet((struct pair *)&words[2]) != 7) return 28u32;

#if defined(FIXED_GAUGE)
    struct gauge *placed = (struct gauge *)(uptr)FIXED_GAUGE;
    placed->level = 110;
    if (fixed_meet(placed) != 117) return 19u32;
#endif
#if defined(NO_STRICT_ALIASING)
    // The pair's second member is the tower's depth.
    towered.depth = 120;
    if (unplaced((struct pair *)((u8 *)&towered.depth - 4), &towered) != 128) return 20u32;
#endif
    return 0u32;
}

global u32 test_main() { return test_entry(); }
