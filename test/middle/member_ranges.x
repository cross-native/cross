// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A store through a variable subscript of an array member stays within that
// member: the record's other members need no second read, and whatever may
// share the member's bytes does.

struct record { u32 count; u32 items[16]; u32 extra[8]; u32 last; };
struct entry { u16 kind; u16 value; u32 *link; };
struct list { u32 count; struct entry entries[12]; u32 total; };
struct outer { struct record inner; u32 rest[4]; };
struct pose { f32 place[3]; f32 turn[3]; f32 scale; };
union both { u32 words[4]; struct { u32 x; u32 y; } pair; };
struct grid { u32 cells[4][4]; u32 used; };
struct open { u32 count; u32 items[]; };

static struct record fixed;

// One read of what the store cannot reach.
[[noinline]] global void once_fill(in struct record *p, in u32 v) {
    for (u32 i = 0u32; i < p->count; i++) p->items[i] = v;
}
[[noinline]] global u32 once_first(in struct record *p, in u32 i, in u32 v) {
    const u32 x = p->count;
    p->items[i] = v;
    return x + p->count;
}
[[noinline]] global u32 once_last(in struct record *p, in u32 i, in u32 v) {
    const u32 x = p->last;
    p->extra[i] = v;
    return x + p->last;
}
[[noinline]] global u32 once_arrays(in struct record *p, in u32 i, in u32 j, in u32 v) {
    const u32 x = p->extra[j];
    p->items[i] = v;
    return x + p->extra[j];
}
[[noinline]] global u32 once_other(in struct record *p, in struct record *q, in u32 i, in u32 v) {
    const u32 x = q->count;
    p->items[i] = v;
    return x + q->count;
}
[[noinline]] global u32 once_nested(in struct outer *p, in u32 i, in u32 v) {
    const u32 x = p->inner.last;
    p->inner.items[i] = v;
    return x + p->inner.last;
}
[[noinline]] global u32 once_object(in u32 i, in u32 v) {
    const u32 x = fixed.count;
    fixed.items[i] = v;
    return x + fixed.count;
}
[[noinline]] global f32 once_floats(in struct pose *p, in u32 i, in f32 v) {
    const f32 x = p->scale;
    p->place[i] = v;
    return x + p->scale;
}
[[noinline]] global u32 once_fields(in struct list *p, in u32 i) {
    const u32 x = p->count;
    p->entries[i].value = (u16)x;
    p->entries[i].link = &p->total;
    return x + p->count;
}

// The first store is dead: no read in between can reach it.
[[noinline]] global u32 store_last(in struct record *p, in u32 i) {
    p->last = 1u32;
    const u32 x = p->items[i];
    p->last = 2u32;
    return x;
}
// Here the read may.
[[noinline]] global u32 store_item(in struct record *p, in u32 i) {
    p->items[2] = 1u32;
    const u32 x = p->items[i];
    p->items[2] = 2u32;
    return x;
}

// Totals beside stores of elements.
[[noinline]] global void total_items(in struct record *p, in u32 n) {
    for (u32 i = 0u32; i < n; i++) {
        p->items[i & 15u32] += i;
        p->last += p->items[(i + 7u32) & 15u32];
    }
}
[[noinline]] global void total_object(in u32 n) {
    for (u32 i = 0u32; i < n; i++) {
        fixed.items[i & 15u32] += i;
        fixed.last += fixed.items[(i + 7u32) & 15u32];
    }
}
// This total is itself an element.
[[noinline]] global void element_total(in struct record *p, in u32 n) {
    for (u32 i = 0u32; i < n; i++) {
        p->items[i & 15u32] += 1u32;
        p->items[3] += p->items[(i + 15u32) & 15u32];
    }
}

// Two reads where the store may reach the bytes.
[[noinline]] global u32 twice_same(in struct record *p, in u32 i, in u32 j, in u32 v) {
    const u32 x = p->items[j];
    p->items[i] = v;
    return x + p->items[j];
}
[[noinline]] global u32 twice_constant(in struct record *p, in u32 i, in u32 v) {
    const u32 x = p->items[3];
    p->items[i] = v;
    return x + p->items[3];
}
[[noinline]] global u32 twice_entry(in struct list *p, in u32 i, in u32 j, in u16 v) {
    const u32 x = (u32)p->entries[j].value;
    p->entries[i].value = v;
    return x + (u32)p->entries[j].value;
}
[[noinline]] global u32 twice_union(in union both *p, in u32 i, in u32 v) {
    const u32 x = p->pair.y;
    p->words[i] = v;
    return x + p->pair.y;
}
[[noinline]] global u32 twice_row(in struct grid *p, in u32 i, in u32 v) {
    const u32 x = p->cells[1][0];
    p->cells[1][i] = v;
    return x + p->cells[1][0];
}
[[noinline]] global u32 twice_pointer(in struct record *p, in u32 *q, in u32 i, in u32 v) {
    const u32 x = p->count;
    q[i] = v;
    return x + p->count;
}
[[noinline]] global u32 twice_element(in struct record *p, in struct record *q, in u32 i, in u32 v) {
    const u32 x = q->items[0];
    p->items[i] = v;
    return x + q->items[0];
}
[[noinline]] global u32 twice_open(in struct open *p, in u32 *q, in u32 i, in u32 v) {
    const u32 x = *q;
    p->items[i] = v;
    return x + *q;
}
[[noinline]] global u32 twice_object(in struct record *p, in u32 i, in u32 v) {
    const u32 x = fixed.items[2];
    p->items[i] = v;
    return x + fixed.items[2];
}

// Both spellings of the subscript name the last element.
struct row { u32 tag; u32 data[256]; };
static struct row table;

[[noinline]] global u32 narrow_object(u32 v) {
    table.data[255] = 3;
    table.data[255u8] = v;
    return table.data[255];
}
[[noinline]] global u32 narrow_pointer(struct row *p, struct row *q, u32 v) {
    p->data[255] = 3;
    q->data[255u8] = v;
    return p->data[255];
}

// Each piece of the packed field can touch any element of the array.
struct sample [[packed]] { u32 value:24; };
struct samples { struct sample data[4]; };
static struct samples readings;

[[noinline]] global u32 change_sample(u32 i, u32 v) {
    const u32 before = readings.data[2].value;
    readings.data[i].value = v;
    return before + readings.data[2].value;
}

global i32 test_entry() {
    if (change_sample(2, 0x123456) != 0x123456) return 26;
    if (change_sample(1, 0xffffff) != 0x2468ac) return 27;
    if (narrow_object(4) != 4) return 24;
    if (narrow_pointer(&table, &table, 8) != 8) return 25;
    struct record r = { .count = 5u32, .last = 9u32 };
    once_fill(&r, 100u32);
    if (r.items[0] != 100u32 || r.items[4] != 100u32 || r.items[5] != 0u32) return 1i32;
    if (once_first(&r, 15u32, 7u32) != 10u32 || r.items[15] != 7u32) return 2i32;
    if (once_last(&r, 7u32, 8u32) != 18u32 || r.extra[7] != 8u32) return 3i32;
    if (once_arrays(&r, 15u32, 7u32, 1u32) != 16u32) return 4i32;
    struct record s = { .count = 2u32 };
    if (once_other(&r, &s, 0u32, 1u32) != 4u32 || once_other(&r, &r, 0u32, 1u32) != 10u32) return 5i32;
    struct outer o = { .inner.last = 3u32 };
    if (once_nested(&o, 15u32, 4u32) != 6u32) return 6i32;
    fixed.count = 11u32;
    if (once_object(0u32, 4u32) != 22u32 || fixed.items[0] != 4u32) return 7i32;
    struct pose pose = { .scale = 1.5f32 };
    if (once_floats(&pose, 2u32, 4.0f32) != 3.0f32 || pose.place[2] != 4.0f32) return 8i32;
    struct list list = { .count = 6u32 };
    if (once_fields(&list, 11u32) != 12u32 || list.entries[11].link != &list.total) return 9i32;

    struct record t = { .last = 1u32 };
    total_items(&t, 20u32);
    if (t.last != 56u32 || t.items[3] != 22u32) return 19i32;
    fixed = (struct record){ .last = 1u32 };
    total_object(20u32);
    if (fixed.last != 56u32 || fixed.items[3] != 22u32) return 20i32;
    struct record e = { .last = 1u32 };
    element_total(&e, 5u32);
    if (e.items[3] != 8u32 || e.items[4] != 1u32) return 21i32;
    if (store_last(&e, 3u32) != 8u32 || e.last != 2u32) return 22i32;
    if (store_item(&e, 2u32) != 1u32 || e.items[2] != 2u32) return 23i32;

    r.items[3] = 1u32;
    if (twice_same(&r, 3u32, 3u32, 50u32) != 51u32) return 10i32;
    if (twice_constant(&r, 3u32, 60u32) != 110u32) return 11i32;
    list.entries[4].value = 5u16;
    if (twice_entry(&list, 4u32, 4u32, 70u16) != 75u32) return 12i32;
    union both both = { .pair = { 1u32, 2u32 } };
    if (twice_union(&both, 1u32, 80u32) != 82u32) return 13i32;
    struct grid grid = { .used = 1u32 };
    grid.cells[1][0] = 3u32;
    if (twice_row(&grid, 0u32, 90u32) != 93u32) return 14i32;
    if (twice_pointer(&r, &r.count, 0u32, 100u32) != 105u32) return 15i32;
    r.items[0] = 2u32;
    if (twice_element(&r, &r, 0u32, 30u32) != 32u32) return 16i32;
    u32 room[4] = { 1u32, 2u32, 3u32, 4u32 };
    if (twice_open((struct open *)room, &room[2], 1u32, 20u32) != 23u32) return 17i32;
    fixed.items[2] = 6u32;
    if (twice_object(&fixed, 2u32, 40u32) != 46u32) return 18i32;
    return 0i32;
}

global i32 test_main() { return test_entry(); }
