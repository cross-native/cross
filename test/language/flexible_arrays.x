// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A structure whose last member omits its array bound: layout, access to the
// elements that follow it, and stores of the whole structure before stores of
// elements that start in its padding.

typedef u8 tail8[] [[aligned(8)]];

struct plain { u32 count; u32 items[]; };
struct tight { u32 count; u8 kind; u8 body[]; };
struct wide { u8 kind; u64 body[]; };
struct pads { u64 key; u32 count; f32 body[]; };
struct item { u16 a; u16 b; };
struct holds { u64 key; u16 count; struct item items[]; };
struct rows { u32 count; i16 cells[][4]; };
struct aligned_body { u32 count; [[aligned(8)]] u8 body[]; };
struct aligned_alias { u32 count; tail8 body; };
struct dense [[packed]] { u8 kind; u32 body[]; };
struct bits { u32 flags : 5; u8 body[]; };
struct bits16 { u32 flags : 5; u16 body[]; };
struct reversed [[byte_order("big")]] { u32 count; u32 items[]; };
struct handlers { u32 count; u32 (*run[])(in u32 value); };
struct list<T, u32 N> { u32 count; T items[][N]; };

$::static_assert(sizeof(struct plain) == 4uptr && $::offsetof(struct plain, items) == 4uptr, "plain");
$::static_assert(sizeof(struct tight) == 8uptr && $::offsetof(struct tight, body) == 5uptr, "tight");
$::static_assert($::offsetof(struct wide, body) == sizeof(struct wide), "wide");
$::static_assert($::alignof(struct wide) == $::alignof(u64), "element alignment");
$::static_assert($::offsetof(struct pads, body) == 12uptr, "pads");
$::static_assert($::offsetof(struct holds, items) == 10uptr, "holds");
$::static_assert($::offsetof(struct plain, items[7]) == 32uptr, "element offset");
$::static_assert($::offsetof(struct rows, cells[3][2]) == 32uptr, "nested element offset");
$::static_assert($::offsetof(struct aligned_body, body) == 8uptr && sizeof(struct aligned_body) == 8uptr, "aligned");
$::static_assert($::offsetof(struct aligned_alias, body) == 8uptr && sizeof(struct aligned_alias) == 8uptr, "alias");
$::static_assert($::offsetof(struct dense, body) == 1uptr && sizeof(struct dense) == 1uptr, "dense");
$::static_assert(sizeof(struct bits) == 4uptr && $::offsetof(struct bits, body) == 1uptr, "bits");
$::static_assert($::offsetof(struct bits16, body) == 2uptr, "bits16");
$::static_assert($::offsetof(struct list<u16, 3>, items[2]) == 16uptr, "generic");

[[storage, aligned(16)]] static u8 arena[256];
static struct plain lone = { 3u32 };
static u32 *const lone_items = lone.items;
static u32 *const arena_third = &((struct plain *)arena)->items[2];

[[noinline]] static u32 fill(in struct plain *p, in u32 n) {
    p->count = n;
    for (u32 i = 0u32; i < p->count; i++) p->items[i] = i * 3u32;
    u32 sum = 0u32;
    for (u32 i = 0u32; i < p->count; i++) sum += p->items[i];
    return sum;
}

// The first element is stored after the header whose padding holds it.
[[noinline]] static f32 header_then_element(in struct pads *p, in u32 n, in f32 x) {
    *p = (struct pads){ .key = 7u64, .count = n };
    p->body[0] = x;
    p->body[1] = x + 1.0f32;
    return p->body[0] + p->body[1];
}
[[noinline]] static f32 through_pointer(in struct pads *p, in f32 *q, in struct pads *from) {
    *p = *from;
    *q = 5.0f32;
    return p->body[0];
}
[[noinline]] static u32 record_elements(in struct holds *p, in struct holds *from) {
    *p = *from;
    p->items[0].a = 11u16;
    p->items[0].b = 12u16;
    p->items[1].a = 13u16;
    return (u32)p->items[0].a + (u32)p->items[0].b + (u32)p->items[1].a + (u32)p->count;
}
[[noinline]] static u32 record_pointer(in struct holds *p, in struct item *q, in struct holds *from) {
    *p = *from;
    q->b = 21u16;
    return (u32)p->items[0].b;
}

[[noinline]] static i32 nested(in struct rows *p, in u32 i, in u32 j) {
    p->cells[i][j] = -9i16;
    return (i32)p->cells[i][j] + (i32)p->count;
}
[[noinline]] static u32 unaligned(in struct dense *p, in u32 i, in u32 v) {
    p->kind = 1u8;
    p->body[i] = v;
    return p->body[i] + (u32)p->kind;
}
[[noinline]] static u32 carrier(in struct bits16 *p, in u16 v) {
    p->body[0] = v;
    p->flags = 9u32;
    p->body[1] = 3u16;
    return (u32)p->body[0] + (u32)p->flags + (u32)p->body[1];
}
[[noinline]] static u32 by_value(in struct plain h, in u32 k) { return h.count + k; }
[[noinline]] static struct tight make(in u32 n) { return (struct tight){ n, 3u8 }; }
[[noinline]] static u32 bytes(in struct tight *p, in u32 n) {
    *p = make(n);
    for (u32 i = 0u32; i < n; i++) p->body[i] = (u8)(i + 1u32);
    u32 sum = (u32)p->kind;
    for (u32 i = 0u32; i < n; i++) sum += (u32)p->body[i];
    return sum;
}
// Elements in the padding of a defined object belong to its storage.
[[noinline]] static u32 own_padding(in u32 v) {
    struct tight h = { v, 1u8 };
    h.body[0] = (u8)v;
    h.body[2] = 7u8;
    return (u32)h.body[0] + (u32)h.body[2] + h.count;
}
[[noinline]] static u32 swapped(in struct reversed *p, in u32 v) {
    p->count = 1u32;
    p->items[1] = v;
    const u8 *raw = (const u8 *)&p->items[1];
    return (u32)raw[0] * 256u32 + (u32)raw[3] + (p->items[1] - v);
}
static u32 twice(in u32 value) { return value * 2u32; }
static u32 next(in u32 value) { return value + 1u32; }
[[noinline]] static u32 dispatch(in struct handlers *p, in u32 value) {
    p->count = 2u32;
    p->run[0] = twice;
    p->run[1] = next;
    for (u32 i = 0u32; i < p->count; i++) value = p->run[i](value);
    return value;
}
[[noinline]] static u32 generic(in struct list<u16, 3> *p, in u32 i) {
    p->items[i][2] = 77u16;
    return (u32)p->items[i][2];
}
[[noinline]] static u32 volatile_items(in volatile struct plain *p) {
    p->items[1] = 4u32;
    return p->items[1] + p->items[1];
}
[[noinline]] static u32 whole_array(in struct plain *p) {
    u32 (*all)[] = &p->items;
    (*all)[3] = 40u32;
    return p->items[3];
}

// The same accesses during translation.
static u32 total(in const u32 *from, in u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; i++) sum += from[i];
    return sum;
}
static u32 words() {
    u32 room[8] = { 0u32 };
    struct plain *p = (struct plain *)room;
    p->count = 3u32;
    for (u32 i = 0u32; i < p->count; i++) p->items[i] = i + 1u32;
    const u32 *second = &p->items[1];
    return total(p->items, p->count) + *second + (u32)(second - p->items);
}
static u32 padding_bytes() {
    u32 room[8] = { 0u32 };
    struct tight *p = (struct tight *)room;
    p->count = 6u32;
    p->kind = 9u8;
    for (u32 i = 0u32; i < p->count; i++) p->body[i] = (u8)(i * 2u32);
    u32 sum = (u32)p->kind;
    for (u32 i = 0u32; i < p->count; i++) sum += (u32)p->body[i];
    return sum;
}
static u32 none() {
    struct plain h = { 0u32 };
    struct plain *p = &h;
    return total(p->items, p->count);
}
$::static_assert($::eval(words()) == 9u32, "words");
$::static_assert($::eval(padding_bytes()) == 39u32, "padding bytes");
$::static_assert($::eval(none()) == 0u32, "no elements");

// Reflection sees the member, whose array has no count.
[[macro]]
static $::meta::tokens tail_shape($::meta::tokens input) {
    $::meta::type t = $::meta::type(input);
    uptr last = $::meta::member_count(t) - 1uptr;
    $::meta::type m = $::meta::member_type(t, last);
    const bool open = $::meta::is_type_kind(m, "array") && $::meta::count(m) == 0uptr;
    if (open && $::meta::member_offset(t, last) == 10uptr && $::meta::align(m) == 2uptr)
        return $::quote { 1i32 };
    return $::quote { 0i32 };
}
$::static_assert(tail_shape!(struct holds) == 1i32, "reflection");

global i32 test_entry() {
    struct plain *p = (struct plain *)arena;
    if (fill(p, 10u32) != 135u32) return 1i32;
    const u32 *first = p->items;
    if (first != (const u32 *)(arena + 4) || *(first + 9) != 27u32) return 2i32;
    if (&p->items[2] != first + 2 || arena_third != first + 2) return 3i32;
    if (header_then_element((struct pads *)arena, 4u32, 2.0f32) != 5.0f32) return 4i32;
    struct pads from = { .key = 1u64, .count = 2u32 };
    struct pads *q = (struct pads *)arena;
    if (through_pointer(q, q->body, &from) != 5.0f32) return 5i32;
    struct holds h = { .key = 1u64, .count = 4u16 };
    struct holds *held = (struct holds *)arena;
    if (record_elements(held, &h) != 40u32) return 6i32;
    if (record_pointer(held, held->items, &h) != 21u32) return 7i32;
    struct rows *r = (struct rows *)arena;
    r->count = 20u32;
    if (nested(r, 3u32, 2u32) != 11i32) return 8i32;
    if (unaligned((struct dense *)arena, 5u32, 0x12345678u32) != 0x12345679u32) return 9i32;
    if (carrier((struct bits16 *)arena, 1000u16) != 1012u32) return 10i32;
    p->count = 6u32;
    if (by_value(*p, 5u32) != 11u32) return 11i32;
    if (bytes((struct tight *)arena, 12u32) != 81u32) return 12i32;
    struct aligned_body *b = (struct aligned_body *)arena;
    if ((uptr)b->body % 8uptr != 0uptr) return 13i32;
    if (own_padding(9u32) != 25u32) return 14i32;
    if (swapped((struct reversed *)arena, 0x01000002u32) != 258u32) return 15i32;
    if (dispatch((struct handlers *)arena, 5u32) != 11u32) return 16i32;
    if (generic((struct list<u16, 3> *)arena, 4u32) != 77u32) return 17i32;
    if (volatile_items(p) != 8u32 || whole_array(p) != 40u32) return 18i32;
    if (lone_items != &lone.count + 1 || lone.count != 3u32) return 19i32;
    return 0i32;
}

global i32 test_main() { return test_entry(); }
