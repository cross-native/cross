// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Stores to a local move to the paths that may read them (-ftree-sink):
// fields that only a call on a rare path reads, fields read after the join
// that the other path still holds, a field overwritten on one path, and
// stores of both arms that meet at their join. Stores stay when every path
// reads them, when a call may read the local through a pointer that a
// global holds, when they are volatile, and before a floating operation
// that traps in place. test_entry returns zero when every result matches,
// and AArch64 calls it through test_main. It runs with -fno-eval-calls, so
// that the calls run.

struct trio { i32 a; i32 b; i32 c; };
struct point { f32 x; f32 y; f32 z; };

global i32 calls;
global i32 total;
global f32 reported;
global struct trio *held;

// Reads all of the record and changes its first field.
[[noinline]] global void absorb(struct trio *t) {
    calls = calls + 1;
    total = total + t->a + 2 * t->b + 4 * t->c;
    t->a = t->a + 100;
}

[[noinline]] global i32 sum_of(in const struct trio *t) { return t->a + t->b + t->c; }

// Keeps the address it receives.
[[noinline]] global void hold(struct trio *t) { held = t; }

// Reads the record that hold kept.
[[noinline]] global i32 peek() { return held->a + held->b + held->c; }

[[noinline]] global void report(in const struct point *at, in const struct point *gap) {
    calls = calls + 1;
    reported = reported + at->x + at->y + at->z + gap->x * 2.0f32 + gap->y * 4.0f32 +
               gap->z * 8.0f32;
}

// Only the rare call reads the record; after the join the common path still
// holds the first two fields, and the call path reloads them.
[[noinline]] global i32 scaled_sum(in const struct trio *v, i32 n, i32 limit) {
    i32 s = 0;
    for (i32 i = 0; i < n; i++) {
        struct trio t;
        t.a = v[i].a * 3;
        t.b = v[i].b - 1;
        t.c = v[i].c + v[i].a;
        if (t.a > limit) absorb(&t);
        s += t.a + t.b;
    }
    return s;
}

// Pairs of points within a reach: a point and the difference live in
// locals whose addresses only the rare report receives.
[[noinline]] global i32 close_pairs(in const struct point *p, i32 n, in const struct point *q,
                                    i32 m, f32 reach) {
    i32 found = 0;
    for (i32 i = 0; i < n; i++) {
        for (i32 j = 0; j < m; j++) {
            struct point at;
            struct point gap;
            at.x = q[j].x + 1.0f32;
            at.y = q[j].y + 1.0f32;
            at.z = q[j].z + 1.0f32;
            gap.x = p[i].x - at.x;
            gap.y = p[i].y - at.y;
            gap.z = p[i].z - at.z;
            if (gap.x > reach || gap.x < -reach) continue;
            if (gap.y > reach || gap.y < -reach) continue;
            if (gap.z > reach || gap.z < -reach) continue;
            found++;
            report(&at, &gap);
        }
    }
    return found;
}

// Both paths read the record.
[[noinline]] global i32 read_both(i32 a, i32 b, i32 k) {
    struct trio t;
    t.a = a;
    t.b = b;
    t.c = a - b;
    i32 r = 0;
    if (k > 0) {
        absorb(&t);
        r = t.a;
    } else {
        r = sum_of(&t) * 2;
    }
    return r + t.b;
}

// hold keeps the record's address, so peek reads it on the path that skips
// absorb too.
[[noinline]] global i32 read_through_global(i32 a, i32 k) {
    struct trio t;
    hold(&t);
    t.a = a;
    t.b = a + 1;
    t.c = a + 2;
    if (k > 0) absorb(&t);
    return peek();
}

// The first field is overwritten before the call on one path and read by
// the call on another; the others are read on both.
[[noinline]] global i32 overwritten(i32 a, i32 k) {
    struct trio t;
    t.a = a;
    t.b = a + 1;
    t.c = a + 2;
    if (k > 0) {
        t.a = k;
        absorb(&t);
        return t.a + t.b;
    }
    if (k < -5) absorb(&t);
    return k;
}

// Both arms store every field; the stores meet after them and move on to
// the rare call.
[[noinline]] global i32 either_arm(i32 a, i32 k, i32 m) {
    struct trio t;
    if (a > 0) {
        t.a = a;
        t.b = 1;
        t.c = 2;
    } else {
        t.a = -a;
        t.b = 3;
        t.c = a * 4;
    }
    if (k > m) absorb(&t);
    return k - m;
}

// A division follows the stores before the first test. Where floating
// operations trap in place (-ffp-exception-behavior=strict), the trap must
// see the stores, which stay; elsewhere they move to the call.
[[noinline]] global i32 trap_after(f32 x, f32 y, i32 k) {
    struct point at;
    at.x = x;
    at.y = y;
    at.z = x + y;
    if (x / y > 1.0f32 && k > 0) report(&at, &at);
    return k;
}

// The volatile store stays before the test.
[[noinline]] global i32 volatile_field(f32 x, i32 k) {
    struct point at;
    *(volatile f32 *)&at.x = x;
    at.y = x + 1.0f32;
    at.z = x + 2.0f32;
    if (k > 0) report(&at, &at);
    return k;
}

global u32 test_entry() {
    struct trio v[4];
    v[0].a = 1; v[0].b = 2; v[0].c = 3;
    v[1].a = 5; v[1].b = 6; v[1].c = 7;
    v[2].a = -2; v[2].b = 0; v[2].c = 9;
    v[3].a = 4; v[3].b = 1; v[3].c = 1;
    calls = 0;
    total = 0;
    // t.a = 3a: 3, 15, -6, 12; limit 10 calls for 15 and 12.
    // s = (3+1) + (115+5) + (-6-1) + (112+0) = 229.
    if ($::runtime(scaled_sum(v, 4, 10)) != 229 || calls != 2) return 1u32;
    // The calls add 15 + 2*5 + 4*12 = 73 and 12 + 0 + 4*5 = 32.
    if (total != 105) return 2u32;
    if ($::runtime(scaled_sum(v, 4, 100)) != 4 + 20 - 7 + 12 || calls != 2) return 3u32;

    struct point p[2];
    struct point q[3];
    p[0].x = 0.0f32; p[0].y = 0.0f32; p[0].z = 0.0f32;
    p[1].x = 10.0f32; p[1].y = 10.0f32; p[1].z = 10.0f32;
    q[0].x = -1.0f32; q[0].y = -1.0f32; q[0].z = -0.5f32;
    q[1].x = 9.0f32; q[1].y = 8.0f32; q[1].z = 9.0f32;
    q[2].x = 4.0f32; q[2].y = -1.0f32; q[2].z = -1.0f32;
    calls = 0;
    reported = 0.0f32;
    // at = q + 1: (0, 0, 0.5), (10, 9, 10), (5, 0, 0). Within 1: p[0] with
    // q[0], gap (0, 0, -0.5); p[1] with q[1], gap (0, 1, 0).
    if ($::runtime(close_pairs(p, 2, q, 3, 1.0f32)) != 2 || calls != 2) return 4u32;
    // 0.5 - 4 + 29 + 4 = 29.5.
    if (reported != 29.5f32) return 5u32;
    if ($::runtime(close_pairs(p, 2, q, 3, 0.25f32)) != 0 || calls != 2) return 6u32;

    calls = 0;
    total = 0;
    // absorb adds 3 + 8 - 4 = 7 and makes a 103.
    if ($::runtime(read_both(3, 4, 1)) != 107 || total != 7) return 7u32;
    if ($::runtime(read_both(3, 4, 0)) != 12 + 4 || calls != 1) return 8u32;

    if ($::runtime(read_through_global(5, 0)) != 18) return 9u32;
    if ($::runtime(read_through_global(5, 2)) != 118 || calls != 2) return 10u32;

    total = 0;
    // k = 3: t = (3, 6, 7): absorb adds 3 + 12 + 28 = 43 and makes a 103.
    if ($::runtime(overwritten(5, 3)) != 109 || total != 43) return 11u32;
    if ($::runtime(overwritten(5, -1)) != -1 || calls != 3) return 12u32;
    // k = -6: t = (5, 6, 7): absorb adds 5 + 12 + 28 = 45.
    if ($::runtime(overwritten(5, -6)) != -6 || total != 88 || calls != 4) return 13u32;

    total = 0;
    // t = (5, 1, 2): absorb adds 5 + 2 + 8 = 15.
    if ($::runtime(either_arm(5, 2, 1)) != 1 || total != 15 || calls != 5) return 14u32;
    // t = (3, 3, -12): absorb adds 3 + 6 - 48 = -39.
    if ($::runtime(either_arm(-3, 4, 0)) != 4 || total != -24 || calls != 6) return 15u32;
    if ($::runtime(either_arm(-3, 0, 4)) != -4 || calls != 6) return 16u32;

    reported = 0.0f32;
    // at = (2, 3, 4) twice: 9 + 4 + 12 + 32 = 57.
    if ($::runtime(volatile_field(2.0f32, 1)) != 1 || reported != 57.0f32) return 17u32;
    if ($::runtime(volatile_field(2.0f32, 0)) != 0 || calls != 7) return 18u32;

    reported = 0.0f32;
    // at = (6, 2, 8) twice: 16 + 12 + 8 + 64 = 100.
    if ($::runtime(trap_after(6.0f32, 2.0f32, 1)) != 1 || reported != 100.0f32 || calls != 8)
        return 19u32;
    if ($::runtime(trap_after(1.0f32, 2.0f32, 1)) != 1 || calls != 8) return 20u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
