// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Calls whose inlining depends on what is known about their paths: a
// parameter that the callee assigns later still holds the constant of the
// call at first, a function sees a constant that all its callers pass
// before its own calls are decided, and a call behind a branch that is
// expected to go the other way, or on the way to a trap, must not grow its
// caller. The expected values come from a C reference.

struct list { u32 *base; i32 count; u32 spare; u32 missing; u32 extra[4]; };

// Large with an unknown index, small with a constant one.
static u32 *place(struct list *l, i32 at) {
    if (at > 0) {
        u32 *p = l->base + at;
        return p >= l->base + l->count ? &l->missing : p;
    } else if (at > -64) {
        return l->base + (l->count + at);
    } else if (at == -64) {
        return &l->spare;
    }
    at = -64 - at;
    if ((l->spare ^ l->missing) & 1) return at <= 3 ? &l->extra[at] : &l->missing;
    return at <= 2 ? &l->extra[at ^ 1] : &l->spare;
}

[[noinline]] global u32 constant(struct list *l) { return *place(l, 2); }
[[noinline]] global u32 variable(struct list *l, i32 at) { return *place(l, at); }

[[noinline]] static u32 agreed(struct list *l, i32 at, u32 x) { return *place(l, at) * x; }
[[noinline]] global u32 agreeing(struct list *l) { return agreed(l, 1, 3) + agreed(l, 1, 5); }

global void note(struct list *l, u32 code) {
    l->spare += code * 5;
    l->missing ^= code << 3;
}

[[noinline]] global u32 usual(struct list *l, u32 x) {
    note(l, x);
    return l->spare ^ l->missing;
}

[[noinline]] global u32 unlikely(struct list *l, u32 x) {
    if ($::expect(x > 1000, 0)) note(l, x);
    return l->spare ^ l->missing;
}

[[noinline]] global u32 fatal(struct list *l, u32 x) {
    if (x == 77) {
        note(l, x);
        $::trap();
    }
    return l->spare ^ l->missing;
}

global u32 test_entry() {
    u32 words[6] = { 11, 22, 33, 44, 55, 66 };
    struct list l = { words, 6, 7, 8, { 1, 2, 3, 4 } };
    u32 h = constant(&l);
    const i32 places[12] = { -68, -67, -66, -65, -64, -5, -3, -1, 1, 2, 5, 9 };
    for (i32 i = 0; i < 12; ++i) h = h * 31 + variable(&l, places[i]);
    h = h * 31 + agreeing(&l);
    h = h * 31 + usual(&l, 6);
    h = h * 31 + unlikely(&l, 5);
    h = h * 31 + unlikely(&l, 1003);
    h = h * 31 + fatal(&l, 76);
    h = h * 31 + variable(&l, -65);
    return h != 1559835395;
}

global u32 test_main() { return test_entry(); }
