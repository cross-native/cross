// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Large records passed on one path only, where the frame is set up late, in
// loops, and below arrays that move the stack pointer.
struct R { u32 w[64]; };
struct B { u32 w[300]; };
global volatile u32 seen;

[[noinline]] global u32 take(struct R r, u32 i) { return r.w[i & 63] * 3 + r.w[0]; }
[[noinline]] global u32 take_big(u32 a, struct B r, u32 i) {
    r.w[i % 300] += a;
    return r.w[i % 300] * 3 + r.w[7];
}

[[noinline]] global u32 late(const struct R* p, u32 i) {
    if (i > 1000) return i;
    return take(*p, i) + 1;
}
[[noinline]] global u32 late_big(const struct B* p, u32 i) {
    if (!p) return i * 7;
    if (i == 5) return take_big(3, *p, i) ^ 9;
    return i + 2;
}

[[noinline]] global u32 repeated(const struct R* p, const struct B* b, u32 n) {
    u32 h = 0;
    for (u32 i = 0; i < n; i++) {
        if (i & 1) h = h * 31 + take(*p, i + h);
        else h = h * 17 + take_big(h, *b, i + 5);
        if (h % 7 == 3) h += late(p, i);
    }
    return h;
}

[[noinline]] global u32 last(const struct R* p, u32 i) { return take(*p, i); }
[[noinline]] global u32 changed(struct R r, u32 i) {
    r.w[3] = i;
    u32 h = take(r, 3);
    r.w[3] = i + 1;
    return h + take(r, 3) + r.w[i & 63];
}

[[noinline]] global u32 moving(const struct R* p, u32 n) {
    u32 h = take(*p, n);
    for (u32 i = 1; i < n; i++) {
        u32 row[i + 3];
        for (u32 k = 0; k < i + 3; k++) row[k] = k * h + i;
        h = h * 5 + take(*p, row[i]);
        h ^= row[i + 2] + row[0];
        if (h & 1) {
            u32 inner[(h & 15) + 1];
            for (u32 k = 0; k <= (h & 15); k++) inner[k] = h >> k;
            h += take(*p, inner[h & 15]) ^ inner[(h & 15) >> 1];
            seen = inner[0];
        }
    }
    return h;
}

static struct R one;
static struct B two;
static u32 word(u32 i) { return (i & 63) * 77 + 3; }
static u32 taken(u32 i) { return word(i) * 3 + 3; }
static u32 taken_big(u32 a, u32 i) {
    u32 at = i % 300, v = at * 1234567 + 11 + a;
    return v * 3 + (at == 7 ? v : 7 * 1234567 + 11);
}

global i32 test_entry() {
    for (u32 i = 0; i < 64; i++) one.w[i] = word(i);
    for (u32 i = 0; i < 300; i++) two.w[i] = i * 1234567 + 11;
    if (late(&one, 7) != taken(7) + 1 || late(&one, 2000) != 2000) return 1;
    if (late_big(&two, 5) != (taken_big(3, 5) ^ 9) || late_big(&two, 6) != 8 ||
        late_big((const struct B*)0, 9) != 63) return 2;
    u32 e = 0;
    for (u32 i = 0; i < 40; i++) {
        e = i & 1 ? e * 31 + taken(i + e) : e * 17 + taken_big(e, i + 5);
        if (e % 7 == 3) e += taken(i) + 1;
    }
    if (repeated(&one, &two, 40) != e) return 3;
    if (last(&one, 9) != taken(9)) return 4;
    if (changed(one, 50) != 50 * 3 + 3 + 51 * 3 + 3 + word(50) || one.w[3] != word(3)) return 5;
    u32 n = 23, h = taken(n);
    for (u32 i = 1; i < n; i++) {
        u32 r = i * h + i, ends = (i + 2) * h + i + i;
        h = h * 5 + taken(r);
        h ^= ends;
        if (h & 1) h += taken(h >> (h & 15)) ^ (h >> ((h & 15) >> 1));
    }
    return moving(&one, n) == h ? 0 : 6;
}

global i32 test_main() { return test_entry(); }
