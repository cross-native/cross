// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Counters that say the same, counters that only count, and the odd pass
// behind an unrolled loop.

struct node { struct node *next; i32 value; };

// Both counters advance once per pass, one of them in front of the exit.
[[noinline]] global i32 walk(struct node *at, i32 n, struct node **last) {
    i32 size = 0;
    for (i32 i = 0; i < n; i++) {
        size++;
        at = at->next;
        if (!at) break;
    }
    *last = at;
    return size;
}
// The index is read behind the loop, where it equals its bound or not.
[[noinline]] global u32 reach(const u8 *p, u32 n, u32 *at) {
    u32 i = 0, sum = 0;
    for (; i < n; ++i) {
        if (p[i] == 9) break;
        sum += p[i];
    }
    *at = i;
    return sum;
}
[[noinline]] global u32 behind(const u8 *p, u32 n, u32 *at) {
    u32 i = 0, sum = 0;
    for (; i < n; ++i) sum += p[i];
    *at = i * 2 + n;
    return sum;
}
[[noinline]] global u32 total(const u32 *a, u32 n) {
    u32 sum = 0;
    for (u32 i = 0; i < n; ++i) sum += a[i];
    return sum;
}
// The pointers step, the counter only counts.
[[noinline]] global void expand(u8 *to, const u8 *from, u32 n) {
    for (u32 i = 0; i < n; ++i, to += 2, from += 1) { to[0] = from[0]; to[1] = 255; }
}
[[noinline]] global void expand_signed(u8 *to, const u8 *from, i32 n) {
    for (i32 i = 0; i < n; ++i, to += 2, from += 1) { to[0] = from[0]; to[1] = 255; }
}
// No address scales by these elements, so a pointer steps over them.
struct field { i32 value, a, b, c; };
[[noinline]] global i32 fields(const struct field *at, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += at[i].value;
    return sum;
}

static struct field items[14];
static struct node nodes[4];
static u8 bytes[24], pairs[50];
static u32 words[9];

global i32 test_main() {
    for (u32 i = 0; i < 3; ++i) nodes[i].next = &nodes[i + 1];
    struct node *last;
    if (walk(nodes, 2, &last) != 2 || last != &nodes[2]) return 1;
    if (walk(nodes, 9, &last) != 4 || last) return 2;
    if (walk(nodes, 0, &last) != 0 || walk(nodes, -3, &last) != 0 || last != nodes) return 3;
    for (u32 i = 0; i < 24; ++i) bytes[i] = (u8)(i % 10);
    u32 at;
    if (reach(bytes, 24, &at) != 36 || at != 9) return 4;
    if (reach(bytes, 5, &at) != 10 || at != 5) return 5;
    if (behind(bytes, 7, &at) != 21 || at != 21 || behind(bytes, 0, &at) != 0 || at != 0) return 6;
    for (u32 i = 0; i < 9; ++i) words[i] = i * i + 1;
    for (u32 n = 0; n < 9; ++n) {
        u32 sum = 0;
        for (u32 i = 0; i < n; ++i) sum += i * i + 1;
        if (total(words, n) != sum) return 7;
    }
    for (u32 n = 0; n < 24; ++n) {
        for (u32 i = 0; i < 50; ++i) pairs[i] = 77;
        if (n & 1) expand(pairs, bytes, n);
        else expand_signed(pairs, bytes, (i32)n);
        for (u32 i = 0; i < 25; ++i)
            if (pairs[2 * i] != (i < n ? bytes[i] : 77u32) || pairs[2 * i + 1] != (i < n ? 255u32 : 77u32)) return 8;
    }
    // Below zero no pass runs, also where the rounded bound is a multiple.
    static const i32 below[4] = {-1, -4, -7, -2147483647 - 1};
    for (u32 i = 0; i < 50; ++i) pairs[i] = 77;
    for (u32 i = 0; i < 4; ++i) expand_signed(pairs, bytes, below[i]);
    for (u32 i = 0; i < 50; ++i) if (pairs[i] != 77) return 9;
    for (i32 i = 0; i < 14; ++i) {
        items[i].value = i * i - 5;
        items[i].a = 100 * i + 7;
    }
    i32 sum = 0;
    for (i32 n = 0; n < 14; sum += n * n - 5, ++n) if (fields(items, n) != sum || fields(items, -n) != 0) return 10;
    if (fields(items, -2147483647 - 1) != 0) return 11;
    return 0;
}
global i32 test_entry() { return test_main(); }
