// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The same sum computed as an unsigned and as a signed integer. The expected
// values come from a C reference.

struct entry { u64 value; u32 tag; u32 pad; };
struct table { struct entry *items; u32 limit; u32 misses; };

[[noinline]] global struct entry *slow(struct table *t, i64 k) {
    t->misses += 1;
    return &t->items[(u64)k % t->limit];
}

// The bound check wraps for zero, the index that follows it does not.
[[noinline]] global struct entry *checked(struct table *t, i64 k) {
    return (u64)k - 1u64 < t->limit ? &t->items[k - 1] : slow(t, k);
}

// A signed difference must not overflow, so the unsigned one after it is
// computed on its own unless signed integers wrap.
[[noinline]] global u64 signed_first(i64 a, i64 b, u64 *into) {
    *into = (u64)((a - b) >> 3);
    return ((u64)a - (u64)b) >> 3;
}

[[noinline]] global u64 unsigned_first(i64 a, i64 b, u64 *into) {
    *into = ((u64)a - (u64)b) >> 3;
    return (u64)((a - b) >> 3);
}

global u32 test_entry() {
    struct entry items[4] = { { 11, 3, 0 }, { 22, 4, 0 }, { 33, 5, 0 }, { 44, 6, 0 } };
    struct table t = { items, 4, 0 };
    u64 h = 7;
    for (i64 k = -2; k < 9; ++k) h = h * 31 + checked(&t, k)->value;
    h = h * 31 + t.misses;
    u64 other = 0;
    h = h * 31 + signed_first(-90, 7, &other);
    h = h * 31 + other;
    h = h * 31 + unsigned_first(-90, 7, &other);
    h = h * 31 + other;
    return h != 2931557238815124686;
}

global u32 test_main() { return test_entry(); }
