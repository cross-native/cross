// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The latch has already read the next iteration's input.
[[noinline]] global u32 sum_links(in u32 *first, in u32 *links) {
    u32 *cursor = first;
    u32 sum = 0;
    do {
        u32 i = *cursor;
        sum += i;
        cursor = &links[i];
    } while (*cursor);
    return sum;
}

[[noinline]] global u32 sum_indices(in u32 *links, in u32 index) {
    u32 sum = 0;
    do {
        index = links[index];
        sum += index;
    } while (links[index]);
    return sum;
}

struct cell {
    struct cell *next;
    u32 value;
};

[[noinline]] global u32 sum_list(in struct cell *cursor) {
    u32 sum = 0;
    do {
        cursor = cursor->next;
        sum += cursor->value;
    } while (cursor->next);
    return sum;
}

[[noinline]] global u32 observe(in volatile u32 *links, in u32 index) {
    u32 sum = 0;
    do {
        index = links[index];
        sum += index;
    } while (links[index]);
    return sum;
}

// The byte write may change the value tested on the way back.
[[noinline]] global u32 update(in u32 *links, in u32 index, in u8 *byte) {
    u32 sum = 0;
    do {
        index = links[index];
        sum += index;
        if (links[index] == 0) break;
        *byte = 0;
    } while (1);
    return sum;
}

struct step {
    u32 limit;
    u16 lower;
    u16 higher;
};

[[noinline]] global u32 prefix(in u32 *data, in u32 count) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) {
        u32 slot = i & 7;
        sum += data[slot];
        data[slot] = sum;
    }
    return sum;
}

[[noinline]] global u32 search(in u16 index, in u32 key) {
    struct step steps[4] = {{key, 0, 0}, {10, 2, 3}, {5, 0, 0}, {20, 0, 0}};
    while (index != 0 && steps[index].limit != key) {
        if (key < steps[index].limit) index = steps[index].lower;
        else index = steps[index].higher;
    }
    return index + key;
}

global u32 test_entry() {
    u32 links[5] = {2, 3, 1, 4, 0};
    u32 root = 2;
    if (sum_links(&root, links) != 10 || sum_indices(links, 0) != 10 ||
        sum_indices(links, 3) != 4 || observe(links, 0) != 10) return 1;
    struct cell last = {0, 5};
    struct cell second = {&last, 9};
    struct cell first = {&second, 21};
    if (sum_list(&first) != 14 || sum_list(&second) != 5) return 2;
    if (search(1, 5) != 7 || search(1, 10) != 11 || search(1, 20) != 23 ||
        search(1, 19) != 19 || search(0, 7) != 7) return 3;
    u32 alias[5] = {0, 2, 3, 4, 0};
    u8 *bytes = (u8 *)&alias[2];
    if (update(alias, 1, bytes[0] ? bytes : bytes + 3) != 2) return 4;
    u32 ring[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    if (prefix(ring, 10) != 40 || ring[0] != 37 || ring[7] != 36) return 5;
    return 0;
}

global u32 test_main() { return test_entry(); }
