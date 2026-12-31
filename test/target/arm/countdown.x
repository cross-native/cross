// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 up(u32 h, u32 n) {
    for (u32 i = 0; i < n; ++i) h ^= h << 3;
    return h;
}

[[noinline]] global u32 mask(u32 a, u32 b) {
    u32 r = a & b;
    if (!r) return 31;
    return r + 2;
}

[[noinline]] global u64 carry(u32 a, u32 b, u64 x, u64 y) {
    u32 r = a - b;
    u64 s = x + y;
    if (!r) return s * 3;
    return s + r;
}

struct link;
struct link { struct link *next; u32 value; };

// The copy of the next element tells whether there is one.
[[noinline]] global struct link *reverse(struct link *list) {
    struct link *last = 0;
    while (list) {
        struct link *next = list->next;
        list->next = last;
        last = list;
        list = next;
    }
    return last;
}

[[noinline]] global u32 ones(u32 x) {
    u32 n = 0;
    while (x) { x = x & (x - 1); ++n; }
    return n;
}

// Neither exit of this loop needs a comparison of its own.
[[noinline]] global i32 trailing(const i32 *t, i32 n) {
    while (n && !t[n - 1]) n--;
    return n;
}

// The difference can wrap, so that its flags tell another order.
[[noinline]] global i32 above(i32 x, i32 y, i32 *result) {
    i32 d = (i32)((u32)x - (u32)y);
    *result = d;
    return d > 0 ? 5 : 9;
}

// The carry of the addition is not that of a comparison with zero.
[[noinline]] global i32 higher(u32 x, u32 y, u32 *result) {
    u32 s = x + y;
    *result = s;
    return s > 0 ? 5 : 9;
}

struct entry { const u8 *name; u32 weight; };

[[noinline]] global u32 length(const u8 *text) {
    u32 n = 0;
    while (text[n]) ++n;
    return n;
}

// Two ways to choose the name run one after the other under opposite
// conditions. No test of the first may stand in front of the second.
[[noinline]] global u32 lengths(const struct entry *entries, const i16 *order, u32 count, const u8 *other) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) {
        const i32 at = order[i];
        const u8 *name;
        if (at == -2) name = other;
        else if (at == -1) name = "row";
        else name = entries[at].name;
        const u32 n = name ? length(name) : 9;
        sum = sum * 16 + n;
    }
    return sum;
}

global volatile u32 initial = 7;

global i32 test_main() {
    const struct entry entries[3] = {{"id", 1}, {0, 2}, {"count", 3}};
    const i16 order[6] = {-1, 2, -2, 0, 1, -1};
    if (lengths(entries, order, initial - 1, "other") != 0x355293) return 14;
    if (lengths(entries, order, initial - 1, 0) != 0x359293) return 15;
    if (up(initial, 0) != 7 || up(initial, 4) != (7 ^ (7 << 12))) return 1;
    if (mask(8, initial) != 31 || mask(initial, 5) != 7) return 2;
    if (carry(initial, 7, 0xffffffffu64, 3) != 0x300000006u64) return 3;
    if (carry(initial, 1, 4, 1) != 11) return 4;
    struct link links[3];
    for (u32 i = 0; i < 3; ++i) { links[i].next = i < 2 ? &links[i + 1] : 0; links[i].value = i + initial; }
    struct link *first = reverse(links);
    if (first->value != 9 || first->next->value != 8 || first->next->next->value != 7 || links[0].next) return 5;
    if (reverse(0)) return 6;
    if (ones(0) != 0 || ones(initial) != 3 || ones(0u32 - initial) != 30) return 7;
    i32 table[4] = {3, 0, (i32)initial, 0};
    if (trailing(table, 4) != 3 || trailing(table, 2) != 1 || trailing(table, 0) != 0) return 8;
    table[0] = 0;
    if (trailing(table, 2) != 0) return 9;
    i32 low;
    u32 sum;
    if (above(-0x7fffffff - 1, (i32)initial, &low) != 5 || low != 0x7ffffff9) return 10;
    if (above(4, (i32)initial, &low) != 9 || above(7, (i32)initial, &low) != 9 || above(8, (i32)initial, &low) != 5) return 11;
    if (higher(0u32 - initial, initial, &sum) != 9 || sum != 0) return 12;
    if (higher(0u32 - 1, initial, &sum) != 5 || sum != 6 || higher(1, initial, &sum) != 5) return 13;
    return 0;
}
