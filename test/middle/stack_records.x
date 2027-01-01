// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct words { u64 a[12]; };

// A register return can read full words from its aligned temporary.
struct small { u32 a[8]; };
[[noinline]] global struct small narrow(struct small p, u32 k) {
    p.a[k & 7] = k;
    return p;
}

[[noinline]] global struct words identity(struct words p) { return p; }
[[noinline]] global u64 element(struct words p, u32 k) { return p.a[k & 7]; }
[[noinline]] global struct words set(struct words p, u32 k) {
    p.a[k & 7] = p.a[10] + 100;
    return p;
}

[[noinline]] global u64 alter(struct words *a, struct words *b, u32 k) {
    a->a[k] += 27;
    b->a[k] += 9;
    return a->a[k] * 5 + b->a[k];
}

// A sibling call would reuse the storage the two pointers name.
[[noinline]] global u64 address(struct words p, struct words q, u32 k) {
    return alter(&p, &q, k);
}

[[noinline]] global u64 weigh(struct words p, struct words q, u32 k) {
    return p.a[11] + q.a[0] + p.a[k] * 3 + q.a[k] * 7;
}

[[noinline]] global u64 reverse(struct words p, struct words q, u32 k) {
    return weigh(q, p, k);
}

[[noinline]] global u64 sum(struct words p, u32 k) {
    u64 before = p.a[k];
    p.a[k] *= 4;
    return element(p, k) + before;
}

[[noinline]] global u64 forward(struct words p, u32 k) {
    return element(p, k) + 1;
}

#if $::has_abi("rvx32") || $::has_abi("rvx64")
// The large unnamed argument travels as a pointer in the integer bank.
[[abi("x"), variadic(void *next "va_list"), noinline]]
global u64 named(struct words p, u32 k, ...) {
    p.a[k] += 12;
    struct words q = $::variadic_next(next, struct words);
    return p.a[k] + q.a[k];
}
#else
[[abi("x"), variadic(void *next "overflow_arg_area"), noinline]]
global u64 named(struct words p, u32 k, ...) {
    p.a[k] += 12;
    return p.a[k] + ((struct words *)next)->a[k];
}
#endif

struct wide [[aligned(64)]] { u64 a[12]; };
[[noinline]] global i32 aligned(const struct wide *p) {
    return ((uptr)p & 63uptr) == 0uptr && p->a[7] == 17;
}
[[noinline]] global i32 over(struct wide p, u32 k) {
    p.a[k] += 12;
    return aligned(&p);
}

// An indirect callee must survive placement of all 22 argument words.
struct row { u32 a[4]; };
typedef u64 (*Sink)(struct row, struct row, struct row, struct row, struct row, u32, u32);

[[noinline]] global u64 consume(struct row a, struct row b, struct row c,
                                struct row d, struct row e, u32 k, u32 m) {
    return a.a[0] + b.a[1] + c.a[2] + d.a[3] + e.a[2] + k + m;
}

[[noinline]] global u64 through(Sink f, struct row r, u32 k) {
    return f(r, r, r, r, r, k, k);
}

global i32 test_entry() {
    struct row r = {{ 1, 2, 3, 4 }};
    if (through(consume, r, 7) != 27) return 11;

    struct small a = {};
    struct small b = narrow(a, 11);
    if (a.a[3] || b.a[3] != 11 || b.a[4]) return 10;
    struct words x, y;
    for (u32 i = 0; i < 12; i++) {
        x.a[i] = i + 1;
        y.a[i] = 60 - i;
    }
    struct words same = identity(x);
    struct words changed = set(x, 6);
    for (u32 i = 0; i < 12; i++) {
        if (same.a[i] != i + 1) return 1;
        if (changed.a[i] != (i == 6 ? 111 : i + 1)) return 2;
    }
    if (element(x, 5) != 6 || forward(x, 3) != 5 || sum(x, 5) != 30) return 3;
    if (reverse(x, y, 5) != 49 + 1 + 55 * 3 + 6 * 7) return 4;
    if (address(x, x, 5) != 33 * 5 + 15) return 5;
    if (address(x, y, 4) != 32 * 5 + 65) return 6;
    if (named(x, 3, x) != 20) return 8;
    struct wide w = {};
    w.a[7] = 5;
    if (!over(w, 7) || w.a[7] != 5) return 9;
    for (u32 i = 0; i < 12; ++i)
        if (x.a[i] != i + 1 || y.a[i] != 60 - i) return 7;
    return 0;
}

global i32 test_main() { return test_entry(); }
