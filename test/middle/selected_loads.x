// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct route {
    u32 threshold;
    u16 below;
    u16 above;
};

[[noinline]] global u32 follow(in struct route *map, in u16 *start, in u32 input) {
    u16 at = *start;
    while (at != 0 && map[at].threshold != input) {
        if (input < map[at].threshold) at = map[at].below;
        else at = map[at].above;
    }
    return at;
}

// The loop-carried sum can put a comparison input in the tied CMOV
// destination, requiring a separate address copy before the select.
[[noinline]] global u32 visits(in struct route *map, in u16 start, in u32 input, in u32 initial) {
    u32 total = 0;
    for (u32 i = 0; i < 7; ++i) {
        u16 at = start;
        while (at != 0 && map[at].threshold != input) {
            if (input < map[at].threshold) at = map[at].below;
            else at = map[at].above;
        }
        total += at;
        input += 3;
    }
    return total + initial;
}

[[noinline]] global u16 *slot(in struct route *map, in u16 *link, in u32 input) {
    while (*link != 0) {
        u16 at = *link;
        if (input == map[at].threshold) break;
        if (input < map[at].threshold) link = &map[at].below;
        else link = &map[at].above;
    }
    return link;
}

[[noinline]] global u32 choose(in u32 *data, in u32 pos, in u32 count) {
    u32 best = pos;
    if (pos + 1u32 < count && data[pos + 1u32] < data[pos]) ++best;
    return data[best] ^ (best << 16);
}

[[noinline]] global u32 changed(in u32 *data, in u32 pos, in u32 *update) {
    u32 best = pos;
    if (data[pos + 1u32] < data[pos]) ++best;
    *update = 42u32;
    return data[best];
}

[[noinline]] global u32 observed(in volatile u32 *data, in u32 pos) {
    u32 best = pos;
    if (data[pos + 1u32] < data[pos]) ++best;
    return data[best];
}

global u32 test_entry() {
    struct route map[5] = {{0, 0, 0}, {0x80000000u32, 2, 3}, {0, 0, 4},
                           {0xffffffffu32, 0, 0}, {7, 0, 0}};
    u16 first = 1;
    if (follow(map, &first, 0x80000000u32) != 1 || follow(map, &first, 0) != 2 ||
        follow(map, &first, 0xffffffffu32) != 3 || follow(map, &first, 7) != 4 ||
        follow(map, &first, 9) != 0 || follow(map, &first, 0x80000001u32) != 0 ||
        follow(map, &map[0].above, 0) != 0) return 1;
    if (slot(map, &first, 0x80000000u32) != &first ||
        slot(map, &first, 0) != &map[1].below ||
        slot(map, &first, 0xffffffffu32) != &map[1].above ||
        slot(map, &first, 9) != &map[4].above) return 5;
    if (visits(map, 1, 1, 11) != 15 || visits(map, 1, 0xffffffffu32, 3) != 6 ||
        visits(map, 1, 0x80000000u32, 6) != 7) return 6;
    u32 values[5] = {9, 2, 2, 5, 1};
    if (choose(values, 0, 5) != 65538 || choose(values, 1, 5) != 65538 ||
        choose(values, 2, 5) != 131074 || choose(values, 3, 5) != 262145 ||
        choose(values, 4, 5) != 262145 || choose(values, 3, 4) != 196613) return 2;
    if (changed(values, 0, &values[1]) != 42 || changed(values, 2, &values[2]) != 42)
        return 3;
    if (observed(values, 3) != 1) return 4;
    return 0;
}

global u32 test_main() { return test_entry(); }
