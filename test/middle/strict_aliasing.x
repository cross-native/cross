// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// With -fstrict-aliasing a load may take the value that an earlier load of
// its location read past a store whose lvalue type cannot access the
// loaded object: `incompatible`, `follow`, and `emit` (whose stores through
// a union member write no pointer member) read each location once, and
// MIPS may start the load in `scheduled` before the store. The other
// functions keep their later loads: past stores through a byte type, a
// may_alias type, a record that holds the loaded type, and the other
// signedness, a record's load past a store of a member's type, and a read
// through a union member past a store of another member's type.
// `local_copy` reads the members of a local copy of a record as directly as
// without the option. test_entry runs the functions, the aliasing ones with
// aliased pointers; it returns zero when every result matches, and AArch64
// calls it through test_main.

typedef f32 loose_f32 [[may_alias]];
struct holder { i32 value; f32 scale; };
union word { f32 real; i32 integer; };
struct point { f32 x; f32 y; f32 z; };
struct anchor { u32 kind; struct point *where; };
struct words { u32 first; u32 second; };
union packet { struct words words; };
struct material { u32 mode; u32 color; };
struct entry { struct material *material; };
struct place { u32 id; struct point *at; };

[[noinline]] global i32 incompatible(in i32 *p, in f32 *q) {
    i32 first = *p;
    *q = 2.0f32;
    return *p - first;
}

[[noinline]] global void follow(in struct point *to, in struct anchor *from) {
    to->x = from->where->x;
    to->y = from->where->y;
    to->z = from->where->z;
}

[[noinline]] global void emit(in union packet *to, in struct entry *from) {
    to->words.first = from->material->mode;
    to->words.second = from->material->color;
}

[[noinline]] global i32 scheduled(in i32 *p, in f32 *q, in f32 value) {
    *q = value;
    return *p + 1;
}

[[noinline]] global i32 byte_store(in i32 *p, in u8 *q) {
    i32 first = *p;
    *q = 0x22u8;
    return *p - first;
}

[[noinline]] global i32 byte_load(in u8 *p, in i32 *q) {
    i32 first = (i32)*p;
    *q = 0x33333333;
    return (i32)*p - first;
}

[[noinline]] global i32 loose(in i32 *p, in loose_f32 *q) {
    i32 first = *p;
    *q = 2.0f32;
    return *p - first;
}

[[noinline]] global i32 record_store(in i32 *p, in struct holder *q, in struct holder *from) {
    i32 first = *p;
    *q = *from;
    return *p - first;
}

[[noinline]] global i32 record_load(in struct holder *p, in i32 *q) {
    struct holder first = *p;
    *q = 5;
    struct holder second = *p;
    return second.value - first.value;
}

[[noinline]] global i32 sign(in i32 *p, in u32 *q) {
    i32 first = *p;
    *q = 0x22222222u32;
    return *p - first;
}

[[noinline]] global i32 union_load(in union word *p, in f32 *q) {
    i32 first = p->integer;
    *q = 2.0f32;
    return p->integer - first;
}

[[noinline]] global i32 punned(in union word *u, in f32 value, in i32 *other) {
    u->real = value;
    *other = 7;
    return u->integer;
}

[[noinline]] global f32 sum3(in f32 x, in f32 y, in f32 z) { return x + y + z; }

[[noinline]] global f32 first(in struct point *at) { return at->x; }

[[noinline]] global f32 local_copy(in struct place *from) {
    struct point at = *from->at;
    return sum3(at.x, at.y + 50.0f32, at.z) + first(&at);
}

global i32 target;
global f32 elsewhere;
global struct holder held;
global struct holder source = { .value = 9, .scale = 0.5f32 };
global union word shared;
global struct point origin = { .x = 1.0f32, .y = 2.0f32, .z = 3.0f32 };
global struct anchor anchored;
global struct point copied;
global struct material paint = { .mode = 3u32, .color = 0xff00ff00u32 };
global struct entry painted = { .material = &paint };
global union packet emitted;

global u32 test_entry() {
    target = 0x11111111;
    if (incompatible(&target, &elsewhere) != 0 || elsewhere != 2.0f32) return 1u32;
    anchored.where = &origin;
    follow(&copied, &anchored);
    if (copied.x != 1.0f32 || copied.y != 2.0f32 || copied.z != 3.0f32) return 2u32;
    emit(&emitted, &painted);
    if (emitted.words.first != 3u32 || emitted.words.second != 0xff00ff00u32) return 13u32;
    struct place placed = { .id = 1u32, .at = &origin };
    if (local_copy(&placed) != 57.0f32) return 14u32;
    target = 41;
    if (scheduled(&target, &elsewhere, 4.0f32) != 42 || elsewhere != 4.0f32) return 3u32;
    target = 0x11111111;
    i32 change = byte_store(&target, (u8 *)&target);
    if (change == 0 || change != target - 0x11111111) return 4u32;
    target = 0x11111111;
    if (byte_load((u8 *)&target, &target) != 0x22) return 5u32;
    target = 0x11111111;
    change = loose(&target, (loose_f32 *)&target);
    if (change != 0x40000000 - 0x11111111 || target != 0x40000000) return 6u32;
    held.value = 0x11111111;
    if (record_store(&held.value, &held, &source) != 9 - 0x11111111 || held.value != 9)
        return 7u32;
    held.value = 3;
    if (record_load(&held, &held.value) != 2) return 8u32;
    target = 0x11111111;
    if (sign(&target, (u32 *)&target) != 0x11111111) return 9u32;
    shared.integer = 0x11111111;
    if (union_load(&shared, &shared.real) != 0x40000000 - 0x11111111) return 10u32;
    if (punned(&shared, 1.5f32, &shared.integer) != 7) return 11u32;
    if (punned(&shared, 1.5f32, &target) != 0x3fc00000) return 12u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
