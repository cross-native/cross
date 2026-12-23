// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Only one path changes the counter before the loop's update, so the paths
// that skip to it need no copy.
struct Cell { u32 value; struct Cell *next; u8 ids[16]; i32 count; };

static u32 lookups;
[[noinline]] static u32 lookup(u32 id, const struct Cell *cell) {
    lookups += id;
    return cell->value + id * 7;
}

[[noinline]] global u32 scan_ids(const struct Cell *cell, u32 key, const u8 *marks) {
    u32 sum = 0;
    for (i32 i = 0; i < cell->count; i++) {
        const u32 id = cell->ids[i];
        if (id == 255) continue;
        if (marks[id] == key) continue;
        if (sum > 1000) continue;
        sum += lookup(id, cell);
        const u32 next = lookup(id + 1, cell);
        if (next > sum) {
            i32 k = 0;
            while (k < cell->count && cell->ids[k] < id) k++;
            i = k - 1;
        }
    }
    return sum;
}

global i32 test_entry() {
    const u8 marks[16] = { [3] = 5, [9] = 5 };
    const struct Cell cell = { .value = 40, .ids = { 1, 255, 3, 4, 9, 11, 2, 8, 255, 12 }, .count = 10 };
    if (scan_ids(&cell, 5, &marks[0]) != 553) return 1;
    return lookups != 85;
}
global i32 test_main() { return test_entry(); }
