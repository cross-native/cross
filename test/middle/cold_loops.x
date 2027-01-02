// Copyright (C) 2027 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that gain by copies of their bodies where they are hot.

struct Shape { i32 pad[12]; i32 tag; };
struct List { i32 count; struct Shape **shapes; };

global void mark(struct List *list, i32 tag) {
    for (i32 i = 0; i < list->count; i++)
        list->shapes[i]->tag = tag;
}

[[cold]] global void mark_cold(struct List *list, i32 tag) {
    for (i32 i = 0; i < list->count; i++)
        list->shapes[i]->tag = tag;
}

global void clear(u32 *to, u32 n) {
    for (u32 i = 0; i < n; i++)
        to[i] = 0;
}

global u32 steps(const u32 *from) {
    u32 sum = 0;
    for (u32 i = 0; i < 8; i++) sum = (sum ^ from[i]) * 31 + i;
    return sum;
}

[[cold]] global u32 steps_cold(const u32 *from) {
    u32 sum = 0;
    for (u32 i = 0; i < 8; i++) sum = (sum ^ from[i]) * 31 + i;
    return sum;
}

global i32 test_main() {
    struct Shape a[5];
    struct Shape *at[5];
    for (i32 i = 0; i < 5; i++) {
        a[i].tag = i;
        at[i] = &a[i];
    }
    struct List list = {5, at};
    mark(&list, 9);
    for (i32 i = 0; i < 5; i++) if (a[i].tag != 9) return 1;
    list.count = 3;
    mark_cold(&list, 4);
    for (i32 i = 0; i < 5; i++) if (a[i].tag != (i < 3 ? 4 : 9)) return 2;
    u32 words[9] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
    clear(words, 7);
    if (words[0] | words[6] || words[7] != 1) return 4;
    const u32 data[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    return steps(data) == steps_cold(data) ? 0 : 3;
}

global i32 test_entry() { return test_main(); }
