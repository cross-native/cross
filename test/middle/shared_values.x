// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Values that are computed twice in other words: the same sum as an unsigned
// and as a signed integer, and a load through a pointer that a branch or a
// loop chose, whose target each path has already read. The expected values
// come from a C reference.

struct entry { u64 value; u32 tag; u32 pad; };
struct table { struct entry *items; u32 limit; u32 misses; };
struct node { const struct node *next; u32 key; };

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

// Both arms have read the tag of what they choose.
[[noinline]] global u32 chosen(const struct entry *a, const struct entry *b, u32 which) {
    const struct entry *e;
    if (which) {
        if (a->tag == 3) return 100;
        e = a;
    } else {
        if (b->tag == 5) return 200;
        e = b;
    }
    return e->tag * 7 + which;
}

// The store may change the tag that the first arm has read.
[[noinline]] global u32 changed(struct entry *a, struct entry *b, u32 *any, u32 which) {
    struct entry *e;
    if (which) {
        if (a->tag == 3) return 100;
        *any = 77;
        e = a;
    } else {
        if (b->tag == 5) return 200;
        e = b;
    }
    return e->tag * 7 + which;
}

// The key of the next node is the key of the current one in the next round.
[[noinline]] global u32 repeats(const struct node *n) {
    u32 count = n->key & 1;
    do {
        const struct node *next = n->next;
        count += next->key == n->key;
        n = next;
    } while (n->key != 0);
    return count;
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
    for (u32 i = 0; i < 4; ++i)
        for (u32 j = 0; j < 4; ++j) h = h * 31 + chosen(&items[i], &items[j], 0) * 3 + chosen(&items[i], &items[j], 1);
    h = h * 31 + changed(&items[1], &items[3], &items[1].tag, 1);
    h = h * 31 + changed(&items[1], &items[3], &items[0].tag, 0);
    h = h * 31 + changed(&items[3], &items[1], &items[0].tag, 1);
    struct node nodes[6] = { { &nodes[1], 5 }, { &nodes[2], 5 }, { &nodes[3], 8 }, { &nodes[4], 8 }, { &nodes[5], 8 }, { 0, 0 } };
    h = h * 31 + repeats(&nodes[0]);
    return h != 14536286946281075073;
}

global u32 test_main() { return test_entry(); }
