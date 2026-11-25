// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each row has an independently mutable limit. The first store of a row
// may shorten its own row or change the next row's first test.
struct Row {
    u16 limit;
    u16 **targets;
};

[[noinline]] global i32 stamp_rows(struct Row *rows, i32 count, u16 value) {
    i32 total = 0;
    for (i32 row = 0; row < count; ++row) {
        struct Row *r = &rows[row];
        i32 i = 0;
        u16 **target = r->targets;
        for (; i < (i32)r->limit; ++i, ++target) {
            **target = value;
        }
        total += i;
    }
    return total;
}

// A separate pointer write can replace the counter's just-stored value.
[[noinline]] global u32 count_steps(u32 *counter, u32 *other, u32 stop) {
    u32 steps = 0;
    for (; *counter < stop; ++steps) {
        *counter = *counter + 1u32;
        *other = stop;
    }
    return steps;
}

[[noinline]] global u32 direct_steps(u32 *counter, u32 stop) {
    u32 steps = 0;
    for (; *counter < stop; ++steps) {
        *counter = *counter + 1u32;
    }
    return steps;
}

global i32 test_entry() {
    u16 payload[3] = { 0u16, 0u16, 0u16 };
    struct Row rows[2];
    u16 *first[4] = { &rows[0].limit, &rows[1].limit, &payload[0], &payload[1] };
    u16 *second[2] = { &payload[0], &payload[2] };
    rows[0].limit = 4u16;
    rows[0].targets = &first[0];
    rows[1].limit = 0u16;
    rows[1].targets = &second[0];
    if (stamp_rows(&rows[0], 0, 2u16) != 0 || rows[0].limit != 4u16) return 1;
    if (stamp_rows(&rows[0], 2, 2u16) != 4) return 2;
    if (rows[0].limit != 2u16 || rows[1].limit != 2u16) return 3;
    if (payload[0] != 2u16 || payload[1] != 0u16 || payload[2] != 2u16) return 4;
    rows[0].limit = 0u16;
    rows[0].targets = (u16 **)0;
    if (stamp_rows(&rows[0], 1, 2u16) != 0) return 5;

    u32 counter = 6u32;
    u32 marker = 0u32;
    if (count_steps(&counter, (u32 *)0, 6u32) != 0u32 || counter != 6u32) return 6;
    counter = 2u32;
    if (count_steps(&counter, &marker, 6u32) != 4u32) return 7;
    if (counter != 6u32 || marker != 6u32) return 8;
    counter = 2u32;
    if (count_steps(&counter, &counter, 6u32) != 1u32 || counter != 6u32) return 9;
    counter = 3u32;
    if (direct_steps(&counter, 7u32) != 4u32 || counter != 7u32) return 10;
    if (direct_steps(&counter, 7u32) != 0u32 || counter != 7u32) return 11;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
