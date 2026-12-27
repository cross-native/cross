// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static u32 calls;
[[noinline]]
static void repair(u32 *p) {
    ++calls;
    *p = 17;
}

#define STEP(a, b) a = (a ^ (a >> 5u32)) * 23u32 + b
#define ROUND STEP(x, y); STEP(y, x); STEP(x, y); STEP(y, x)
#define LARGE \
    u32 x = *p; \
    u32 y = *q; \
    ROUND; ROUND; ROUND; ROUND; \
    return x + y

#ifndef SHORT_PATH
#define SHORT_PATH
#endif

// The caller can already have *q. A repair can invalidate it through p.
#define BODY(name, before) \
    static u32 name(u32 *p, u32 *q) { \
        before \
        if (*p == 0u32) repair(p); \
        if (*q < 30u32) SHORT_PATH { \
            *p += 1u32; \
            return *q; \
        } \
        LARGE; \
    }

[[link_name("guard")]] BODY(guard, )
[[noinline, link_name("blocked")]] BODY(blocked, )
[[link_name("writing")]] BODY(writing, ++*p;)
[[link_name("addressed")]] BODY(addressed, )
[[link_name("observing")]] BODY(observing, (void)*(volatile u32 *)p;)
typedef u32 (*Callback)(u32 *, u32 *);
global Callback pointer = addressed;

[[link_name("recursive")]]
static u32 recursive(u32 *p, u32 *q) {
    if (*p == 0u32) repair(p);
    if (*q < 30u32) return *q + 1u32;
    if (*q == 31u32) {
        *q = 5;
        return recursive(p, q);
    }
    LARGE;
}

[[noinline]]
global u32 exercise(u32 *p, u32 *q, u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        u32 before = *q;
        sum += guard(p, q) + before;
    }
    return sum;
}

global u32 elsewhere(u32 *p, u32 *q) {
    u32 sum = guard(p, q);
    sum += writing(p, q);
    sum += observing(p, q);
    return sum;
}

global u32 exclusions(u32 *p, u32 *q, u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) {
        sum += blocked(p, q);
        sum += writing(p, q);
        sum += observing(p, q);
        sum += addressed(p, q);
        sum += recursive(p, q);
    }
    return sum;
}

global u32 test_main() {
    u32 x = $::runtime(0u32);
    u32 y = $::runtime(37u32);
    if (exercise(&x, &x, 3) != 18 + 37 + 39 || x != 20 || calls != 1) return 1;
    if (exercise(&x, &y, 1) != blocked(&x, &y) + y || x != 20 || calls != 1) return 2;
    x = 0;
    y = 9;
    if (exercise(&x, &y, 2) != 36 || x != 19 || calls != 2) return 3;
    if (pointer != &addressed || exclusions(&x, &y, 1) != 46 || x != 24) return 4;
    y = 31;
    if (recursive(&x, &y) != 6 || y != 5) return 5;
    return 0;
}
