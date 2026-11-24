// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Functions whose frame saves registers in their prologue block and whose
// first statement tests a loaded value: a field of an argument, a global,
// a field behind a pointer field, and a floating field against a value
// kept across calls. `tally` keeps its frame out of an early return, so
// its prologue opens a later block. test_entry returns zero when every
// result matches values worked out by hand; prologue_saves.cmake checks
// that with -fschedule-insns2 a save separates each first load from its
// reader.

struct parcel { i32 kind; i32 size; i32 owner; i32 extra; };
struct chain { struct chain *next; i32 count; f32 weight; };

global volatile i32 trace;
global i32 enabled = 1;

[[noinline, runtime_only]]
global i32 consume(in i32 *slot, in i32 value) {
    trace = trace + value;
    return *slot + value;
}

[[noinline, runtime_only]]
global i32 refuse(in struct parcel *p) {
    trace = trace - 1;
    return p->size * 2;
}

[[noinline, runtime_only]]
global f32 scale(in f32 value) {
    trace = trace + 1;
    return value * 2.0f32;
}

[[noinline]]
global i32 deliver(in struct parcel *p, in i32 *slots) {
    i32 total;
    if (p->kind != 0) {
        total = consume(&slots[p->owner], p->size);
        total += consume(&slots[p->owner + 1], p->extra);
    } else {
        total = refuse(p);
    }
    return total + p->kind;
}

[[noinline]]
global i32 deliver_enabled(in struct parcel *p, in i32 *slots) {
    i32 total;
    if (enabled != 0) {
        total = consume(&slots[p->owner], p->size);
        total += consume(&slots[p->owner + 1], p->extra);
    } else {
        total = refuse(p);
    }
    return total + p->size;
}

[[noinline]]
global i32 follow(in struct chain *c, in i32 *slots) {
    i32 total;
    if (c->next->count > 2) {
        total = consume(&slots[0], c->next->count);
        total += consume(&slots[1], c->count);
    } else {
        total = consume(&slots[2], c->count);
    }
    return total + c->next->count;
}

[[noinline]]
global f32 weigh(in struct chain *c, in f32 limit) {
    f32 result;
    if (c->weight < limit) {
        result = scale(c->weight) + limit;
        result = result + scale(limit);
    } else {
        result = scale(limit) - c->weight;
    }
    return result + limit;
}

[[noinline]]
global i32 tally(in struct parcel *p, in i32 *slots, in i32 n) {
    if (n == 0) return -1;
    i32 total = 0;
    if (p->owner != 0) total = consume(&slots[p->owner], n);
    total += consume(&slots[0], p->size);
    return total + n;
}

global i32 test_entry() {
    i32 slots[8];
    for (i32 i = 0; i < 8; ++i) slots[i] = 10 * i;
    struct parcel full = { 3, 5, 2, 7 };
    struct parcel empty = { 0, 4, 1, 9 };
    // 20 + 5, then 30 + 7, plus the kind.
    if (deliver(&full, &slots[0]) != 65) return 1;
    // Twice the size, plus the kind 0.
    if (deliver(&empty, &slots[0]) != 8) return 2;
    // 10 + 4, then 20 + 9, plus the size.
    if (deliver_enabled(&empty, &slots[0]) != 47) return 3;
    enabled = 0;
    if (deliver_enabled(&full, &slots[0]) != 15) return 4;
    enabled = 1;
    struct chain tail = { (struct chain *)0, 6, 1.5f32 };
    struct chain head = { &tail, 1, 0.25f32 };
    struct chain low = { &head, 3, 4.0f32 };
    // 0 + 6, then 10 + 1, plus 6.
    if (follow(&head, &slots[0]) != 23) return 5;
    // head's count is 1: 20 + 3, plus 1.
    if (follow(&low, &slots[0]) != 24) return 6;
    // 0.5 + 3, then plus 6, plus 3.
    if (weigh(&head, 3.0f32) != 12.5f32) return 7;
    // 6 - 4, plus 3.
    if (weigh(&low, 3.0f32) != 5.0f32) return 8;
    if (tally(&full, &slots[0], 0) != -1) return 9;
    // 20 + 4, then 0 + 5, plus 4.
    if (tally(&full, &slots[0], 4) != 33) return 10;
    struct parcel unowned = { 1, 6, 0, 0 };
    // 0 + 6, plus 2.
    if (tally(&unowned, &slots[0], 2) != 8) return 11;
    return 0;
}
