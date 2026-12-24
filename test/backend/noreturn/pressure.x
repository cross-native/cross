// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A private function that never returns keeps more values than there are
// registers in its loop. No caller sees which registers it writes.
struct State { uptr sp, ra; u32 kept[9]; };
#define KEPT(X) X(0, s0) X(1, s1) X(2, s2) X(3, s3) X(4, s4) X(5, s5) X(6, s6) X(7, s7) X(8, fp)
#define BIND(i, name) register u32 name #name;

[[naked, noinline, returns_twice, clobber("memory")]]
static u32 checkpoint(in struct State *state "a0") -> "v0" {
    register uptr sp "sp";
    register uptr ra "ra";
    register u32 result "v0";
    KEPT(BIND)
    state->sp = sp;
    state->ra = ra;
#define SAVE(i, name) state->kept[i] = name;
    KEPT(SAVE)
    result = 0u32;
    goto (label)ra;
}

[[naked, noinline, noreturn, clobber("ra", "v0", "s0", "s1", "s2", "s3", "s4", "s5", "s6", "s7")]]
static void resume(in struct State *state "a0") {
    register uptr sp "sp";
    register uptr ra "ra";
    register u32 result "v0";
    KEPT(BIND)
#define LOAD(i, name) name = state->kept[i];
    KEPT(LOAD)
    sp = state->sp;
    ra = state->ra;
    result = 9u32;
    goto (label)ra;
}

#define EACH(X) X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) X(10) X(11) X(12) X(13) X(14) X(15) \
    X(16) X(17) X(18) X(19) X(20) X(21) X(22) X(23) X(24) X(25) X(26) X(27) X(28) X(29) X(30) X(31)
#define PAIRS(X) X(0, 9) X(1, 4) X(2, 30) X(3, 17) X(4, 25) X(5, 12) X(6, 31) X(7, 2) X(8, 21) X(9, 14) \
    X(10, 5) X(11, 28) X(12, 7) X(13, 19) X(14, 0) X(15, 23) X(16, 10) X(17, 3) X(18, 26) X(19, 15) X(20, 8) \
    X(21, 29) X(22, 1) X(23, 18) X(24, 11) X(25, 6) X(26, 22) X(27, 13) X(28, 24) X(29, 16) X(30, 27) X(31, 20)

struct Node { struct Node *next; i32 active, count; };
static struct Node nodes[32];
static volatile i32 port[32];
static struct State saved;

[[noinline]] static void drive(in i32 rounds) {
#define TAKE(i) struct Node *p##i = &nodes[port[i]];
    EACH(TAKE)
    while (1) {
#define SET(i) p##i->active = rounds + i;
        EACH(SET)
#define ADD(i, j) p##i->count += p##j->active;
        PAIRS(ADD)
#define CLEAR(i) p##i->active = 0;
        EACH(CLEAR)
#define STEP(i, j) if (p##i->count & 1) p##i = p##j->next;
        PAIRS(STEP)
        if (--rounds == 0) resume(&saved);
    }
}

static struct Node expected[32];
static struct Node *place[32];
static const i32 pairs[32] = {
#define SECOND(i, j) j,
    PAIRS(SECOND)
};

[[noinline]] static void reset(struct Node *list) {
    for (i32 i = 0; i < 32; i++) {
        list[i].next = &list[(i * 11 + 5) & 31];
        list[i].active = 0;
        list[i].count = i * i;
    }
}

global u32 test_entry() {
    reset(nodes);
    reset(expected);
    for (i32 i = 0; i < 32; i++) {
        port[i] = (i * 5 + 3) & 31;
        place[i] = &expected[(i * 5 + 3) & 31];
    }
    for (i32 round = 6; round != 0; round--) {
        for (i32 i = 0; i < 32; i++) place[i]->active = round + i;
        for (i32 i = 0; i < 32; i++) place[i]->count += place[pairs[i]]->active;
        for (i32 i = 0; i < 32; i++) place[i]->active = 0;
        for (i32 i = 0; i < 32; i++) if (place[i]->count & 1) place[i] = place[pairs[i]]->next;
    }
    if (checkpoint(&saved) == 0u32) {
        drive(6);
        return 1u32;
    }
    for (i32 i = 0; i < 32; i++) {
        if (nodes[i].count != expected[i].count) return 2u32;
        if (nodes[i].active != expected[i].active) return 3u32;
    }
    return 0u32;
}
