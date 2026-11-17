// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A member access accesses the record whose member it names, so with
// -fstrict-aliasing a load through one record keeps its value past stores
// through members of records that may not share storage with it: the loops
// of `unrelated`, `cast_through`, and `byte_member` load their count once,
// and `forwarded` reads `count` once. Records that may share storage keep
// the reload: `nested`, where one record holds the other, and `shared`,
// whose records are members of one union; so do stores through a byte
// pointer (`raw_bytes`) and through a may_alias record (`loose_store`),
// and loads through a member or element of a may_alias record, however
// deep (`loose_member`, `loose_element`).
// test_entry runs them, those that keep their loads with storage that the
// stores reach, and returns zero when every result matches; AArch64 calls
// it through test_main.

struct track { u32 flags; u16 count; };
struct channel { u32 time; u16 key; };
struct page { u8 bytes[6]; u16 key; };
struct loose [[may_alias]] { u32 time; u16 key; };

struct item { u16 key; u16 spare; };
struct shelf { struct item first; u16 count; };

struct left { u16 key; u16 spare; };
struct right { u16 count; u16 spare; };
union either { struct left left; struct right right; };

struct leaf { u16 key; u16 spare; };
struct wrapper [[may_alias]] { struct leaf first; struct leaf list[2]; };
struct note { u16 count; u16 spare; };

[[noinline]] global u32 unrelated(in struct track *t, in struct channel **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)t->count; i++) {
        c[i]->key = 0u16;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 cast_through(in struct track *t, in u32 **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)t->count; i++) {
        ((struct channel *)c[i])->key = 0u16;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 byte_member(in struct track *t, in struct page **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)t->count; i++) {
        c[i]->bytes[2] = 0u8;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 forwarded(in struct track *t, in struct channel *c) {
    const u32 first = (u32)t->count;
    c->key = 7u16;
    return first + (u32)t->count;
}

[[noinline]] global u32 nested(in struct shelf *s, in struct item **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)s->first.key; i++) {
        c[i]->key = 0u16;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 shared(in struct right *r, in struct left **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)r->count; i++) {
        c[i]->key = 0u16;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 raw_bytes(in struct track *t, in u8 **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)t->count; i++) {
        *c[i] = 0u8;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 loose_store(in struct track *t, in struct loose **c) {
    u32 done = 0u32;
    for (i32 i = 0; i < (i32)t->count; i++) {
        c[i]->key = 0u16;
        done = done + 1u32;
    }
    return done;
}

[[noinline]] global u32 loose_member(in struct wrapper *w, in struct note *n) {
    const u32 first = (u32)w->first.key;
    n->count = 5u16;
    return first + (u32)w->first.key;
}

[[noinline]] global u32 loose_element(in struct wrapper *w, in struct note *n) {
    const u32 first = (u32)w->list[1].key;
    n->count = 5u16;
    return first + (u32)w->list[1].key;
}

global struct track tracked;
global struct channel channels[4];
global struct channel *channel_list[4];
global struct page pages[4];
global struct page *page_list[4];
global struct shelf stocked;
global struct item *item_list[4];
global union either overlaid;
global struct left *left_list[4];
global u8 *byte_list[4];
global struct loose *loose_list[4];
global u32 *word_list[4];
global struct note notes[3];

global u32 test_entry() {
    for (u32 i = 0u32; i < 4u32; ++i) {
        channels[i].key = 9u16;
        channel_list[i] = &channels[i];
        word_list[i] = (u32 *)&channels[i];
        page_list[i] = &pages[i];
        item_list[i] = &stocked.first;
        left_list[i] = &overlaid.left;
    }
    tracked.count = 3u16;
    if (unrelated(&tracked, channel_list) != 3u32 || channels[2].key != 0u16 ||
        channels[3].key != 9u16) {
        return 1u32;
    }
    if (cast_through(&tracked, word_list) != 3u32) return 2u32;
    if (byte_member(&tracked, page_list) != 3u32) return 3u32;
    if (forwarded(&tracked, &channels[0]) != 6u32 || channels[0].key != 7u16) return 4u32;
    // The first store zeroes the bound that the loops read.
    stocked.first.key = 3u16;
    if (nested(&stocked, item_list) != 1u32) return 5u32;
    overlaid.right.count = 3u16;
    if (shared(&overlaid.right, left_list) != 1u32) return 6u32;
    // The byte of `count` that holds its low bits, in either byte order.
    u16 order = 1u16;
    u8 *low = (u8 *)&tracked.count;
    if (*(u8 *)&order == 0u8) low = low + 1;
    tracked.count = 3u16;
    for (u32 i = 0u32; i < 4u32; ++i) byte_list[i] = low;
    if (raw_bytes(&tracked, byte_list) != 1u32) return 7u32;
    tracked.count = 3u16;
    for (u32 i = 0u32; i < 4u32; ++i) loose_list[i] = (struct loose *)&tracked;
    if (loose_store(&tracked, loose_list) != 1u32) return 8u32;
    // The wrapper's members are the notes' counts.
    struct wrapper *wrapped = (struct wrapper *)&notes[0];
    notes[0].count = 2u16;
    if (loose_member(wrapped, &notes[0]) != 7u32) return 9u32;
    notes[2].count = 3u16;
    if (loose_element(wrapped, &notes[2]) != 8u32) return 10u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
