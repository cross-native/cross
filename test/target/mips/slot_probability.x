// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sample { u32 tag; u32 pad[3]; u32 data; u32 mask; };

// The tag proves the field read safe. The alternate pointer may be null.
[[noinline, runtime_only]]
global u32 pick(in const struct Sample *s, in const u32 *alt) {
    if (s->tag != 0) return s->data ^ s->mask;
    return *alt + 8;
}

[[noinline, runtime_only]]
global u32 write_low(in u32 gate, in u32 x, in u32 *dst) {
    if (gate >= 8) return (x >> 3) ^ gate;
    *dst = x + 13;
    return x ^ gate;
}

[[noinline, runtime_only]]
global u32 filter(in const struct Sample *s, in const struct Sample *key, in u32 limit) {
    if (s->tag != key->tag ||
        s->data != key->data ||
        s->mask != key->mask) {
        s = 0;
    }
    if (s == 0) return limit;
    if (s->pad[0] > limit) return s->pad[1];
    return s->pad[2] + limit;
}

global i32 test_entry() {
    struct Sample item;
    item.tag = 7;
    item.data = 31;
    item.mask = 3;
    item.pad[0] = 10;
    item.pad[1] = 13;
    item.pad[2] = 4;
    if (pick(&item, 0) != 28) return 1;
    struct Sample key = item;
    if (filter(&item, &key, 2) != 13 || filter(&item, &key, 10) != 14) return 2;
    key.mask = 9;
    if (filter(&item, &key, 6) != 6) return 3;
    key.mask = item.mask;
    key.data = 2;
    if (filter(&item, &key, 6) != 6) return 4;
    key.data = item.data;
    key.tag = 0;
    if (filter(&item, &key, 6) != 6) return 5;
    if (pick(&key, &item.pad[1]) != 21) return 6;
    u32 dst = 1;
    if (write_low(8, 16, &dst) != 10 || dst != 1) return 7;
    if (write_low(5, 16, &dst) != 21 || dst != 29) return 8;
    return 0;
}
