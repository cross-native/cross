// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct triple { u64 a; u64 b; u64 c; };
[[abi("aapcs64")]] {
    [[noinline]] global u64 combine(in u64 a,in u64 b,in u64 c,in u64 d,in u64 e,
                                    in u64 f,in u64 g,in u64 h,in u64 i,in u64 j) {
        return a + 2u64*i + 3u64*j;
    }
    [[noinline]] global u64 swap(in u64 a,in u64 b,in u64 c,in u64 d,in u64 e,
                                 in u64 f,in u64 g,in u64 h,in u64 i,in u64 j) {
        [[musttail]] return combine(a,b,c,d,e,f,g,h,j,i);
    }
    [[noinline]] global struct triple mix(in struct triple x, in struct triple y) {
        x.c = x.a + y.b;
        return x;
    }
    [[noinline]] global struct triple forward(in struct triple a, in struct triple b) {
        b.a += 1u64;
        [[musttail]] return mix(b, a);
    }
}
[[noinline]] global u64 last(in u64 a0, in u64 a1, in u64 a2, in u64 a3, in u64 a4, in u64 a5, in u64 a6, in u64 a7, in u64 a8, in u64 a9, in u64 a10, in u64 a11, in u64 a12, in u64 a13, in u64 a14, in u64 a15, in u64 a16, in u64 a17) { return a0 + a16 + a17; }
[[noinline]] global u64 pass(in u64 a0, in u64 a1, in u64 a2, in u64 a3, in u64 a4, in u64 a5, in u64 a6, in u64 a7, in u64 a8, in u64 a9, in u64 a10, in u64 a11, in u64 a12, in u64 a13, in u64 a14, in u64 a15, in u64 a16, in u64 a17) {
    [[musttail]] return last(a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17);
}
// The two paths ending in drop both restore the frame before the
// common continuation. A shared call still needs its frame and spill.
struct hooks {
    i32 track;
    i32 (*size)(void *);
    void (*drop)(void *);
};
global struct hooks callbacks;
global u64 totals[2];

global void release(void *p) {
    if (!p) return;
    if (callbacks.track) {
        totals[0] -= callbacks.size(p);
        totals[1]--;
        callbacks.drop(p);
    } else {
        callbacks.drop(p);
    }
}

struct buffer { u64 *refs; u64 capacity; u64 used; u8 small; };
[[noinline]] global void reset(struct buffer *p) {
    if (!p->small) {
        u64 *rc = p->refs;
        if (*rc < 2) release(rc);
    }
    p->capacity = 100;
    p->used = 0;
    p->small = 1;
}

static i32 measure(void *p) { return (i32)*(u64 *)p; }
static void drop(void *p) { *(u64 *)p = 0; }

global i32 test_main() {
    if (swap(1,2,3,4,5,6,7,8,9,10) != 48u64) return 1;
    struct triple a = {1, 17, 3};
    struct triple b = {19, 23, 29};
    struct triple c = forward(a, b);
    if (c.a != 20u64 || c.b != 23u64 || c.c != 37u64 || b.a != 19u64) return 2;
    if (pass(1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18) != 36u64) return 3;
    u64 refs = 1;
    struct buffer buf = {&refs, 42, 7, 0};
    totals[0] = 1;
    totals[1] = 1;
    callbacks.size = measure;
    callbacks.drop = drop;
    callbacks.track = 1;
    reset(&buf);
    if (refs || totals[0] || totals[1] || !buf.small || buf.capacity != 100 || buf.used) return 4;
    callbacks.track = 0;
    buf.small = 0;
    refs = 1;
    reset(&buf);
    if (refs || totals[0] || totals[1] || !buf.small) return 5;
    refs = 3;
    reset(&buf);
    if (refs != 3) return 6;
    return 0;
}
