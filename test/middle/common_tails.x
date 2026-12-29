// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Paths that end alike before they meet, with other values, fewer paths, or
// accesses that must keep their order. Translation evaluates digest too, and
// test_entry returns zero if both results agree.

struct Cell { u32 value; u32 tag; };
struct State { u32 mode; u32 count; u32 words[4]; };

[[noinline]] static u32 step(u32 a, u32 b, u32 c) { return a * 31 + b * 7 + c; }

// Every handler ends with the same fetch, some with the same push.
[[noinline]] global u32 run(const u8 *code, struct Cell *top, u32 k) {
    for (;;) {
        const u32 op = *code++;
        switch (op) {
        case 0: return top[-1].value + top[-1].tag * 1000;
        case 1: top->value = k; top->tag = 1; top++; break;
        case 2: top->value = op * k; top->tag = 1; top++; break;
        case 3: top->value = *code++; top->tag = 1; top++; break;
        case 4: top[-2].value += top[-1].value; top--; break;
        case 5: top[-1].value = step(top[-1].value, k, 3); break;
        case 6: top[-1].value = step(k, top[-1].value, 3); break;
        default: top[-1].tag += 2; break;
        }
    }
}

// One store and one return remain.
[[noinline]] global u32 finish(struct State *s, u32 what) {
    u32 result;
    if (what == 1) { result = 10; s->mode = 5; }
    else if (what == 2) { result = 20; s->mode = 6; }
    else if (what == 3) { result = 30; s->mode = 9; }
    else if (what == 4) { s->words[1] = what; result = 40; s->mode = 11; }
    else { result = 50; s->mode = 12; }
    s->count += result;
    return s->mode + result;
}

// The calls differ in one argument.
[[noinline]] global u32 calls(u32 a, u32 b) {
    u32 sum = a;
    if (b & 1) sum = step(a + 5, 100, 7);
    else if (b & 2) sum = step(b, 100, 7);
    else if (b & 4) sum = step(a ^ b, 100, 7);
    else sum = step(a - b, 100, 7);
    return sum ^ b;
}

// The load reads what one path stored, so it stays behind that store.
[[noinline]] global u32 ordered(u32 *p, u32 *q, u32 what) {
    u32 seen;
    if (what == 0) { seen = *q; *p = 7; }
    else if (what == 1) { *p = 9; seen = *q; }
    else if (what == 2) { *q = 11; seen = *q; }
    else { seen = *q; *p = 13; *q = 15; }
    return seen * 100 + *p * 10 + *q;
}

// The accesses that all the paths end with are volatile.
[[noinline]] global u32 watched(volatile u32 *p, u32 what) {
    if (what & 1) *p = what;
    else *p = what + 1;
    return *p;
}

// A path also needs the value that it hands to the join.
[[noinline]] global u32 kept(const u32 *p, u32 what) {
    u32 x, y = 0;
    if (what == 0) { x = p[0] + 3; y = x * x; }
    else if (what == 1) { x = p[1] + 3; }
    else { x = p[2] + 3; y = p[2] ^ x; }
    return x * 5 + y;
}

// The paths' own objects end with them.
[[noinline]] global u32 scoped(u32 n, u32 *to) {
    if (n & 1) { u32 local[4] = { n, 2, 3, 4 }; local[n & 3] += 5; to[0] = local[1] + local[3]; }
    else { u32 other[4] = { 9, 8, n, 6 }; other[n & 3] += 5; to[0] = other[1] + other[2]; }
    return to[0] * 3;
}

// The join is a loop's header, and the entry computes what the latches do.
[[noinline]] global u32 around(u32 n, u32 seed) {
    u32 x = seed * 3 + 1, i = 0;
    while (i < n) {
        ++i;
        if (x & 4) { x = (x ^ i) * 3 + 1; continue; }
        if (x & 8) { x = (x + i) * 3 + 1; continue; }
        x = (x - i) * 3 + 1;
    }
    return x;
}

[[noinline]] global f64 scaled(f64 x, u32 what) {
    f64 r;
    if (what == 0) r = (x + 1.5) * 0.25;
    else if (what == 1) r = (x - 2.5) * 0.25;
    else if (what == 2) r = (x * x) * 0.75;
    else r = -x;
    return r;
}

[[noinline]] global u32 digest(u32 k) {
    u32 h = 17;
    struct Cell cells[8];
    const u8 script[] = { 1, 2, 3, 40, 4, 5, 7, 6, 4, 7, 1, 4, 0 };
    h = h * 31 + run(script, cells, k + 2);
    struct State s = { .mode = 1, .count = 2, .words = { 3, 4, 5, 6 } };
    for (u32 i = 0; i < 6; ++i) h = h * 31 + finish(&s, i + k) + s.words[1] + s.count;
    for (u32 i = 0; i < 9; ++i) h = h * 31 + calls(i * 3 + k, i);
    for (u32 i = 0; i < 8; ++i) {
        u32 one = 1, two = 2;
        h = h * 31 + ordered(&one, i & 4 ? &one : &two, i & 3) + one + two;
        h = h * 31 + kept(&s.words[k], i & 3) + scoped(i + k, &one) + one + around(i, k + i);
        h = h * 31 + (u32)(i32)(scaled((f64)(i32)(i * 4), i & 3) * 64.0);
    }
    return h;
}

static const u32 expected = digest(1);

global u32 test_entry() {
    volatile u32 one = 1, cell = 5;
    if (digest(one) != expected) return 1;
    for (u32 i = 0; i < 4; ++i) if (watched(&cell, i) != (i | 1)) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
