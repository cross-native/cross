// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Sample {
    u32 key;
    u32 data;
};

// The exit address is formed after both the index and the data test.
[[noinline]] global u32 walk_back(in struct Sample *samples, in uptr count,
                                  in u32 limit) {
    uptr i = count;
    u32 result = 0u32;
    while (i != 0 && samples[i - 1].key < limit) {
        samples[i].data = samples[i - 1].data;
        result += samples[i - 1].data;
        --i;
    }
    samples[i].data = result;
    return samples[i].data;
}

// The body pointer may start at the base on a zero-trip path, but the
// exit must still address the original index.
[[noinline]] global u32 mark_exit(in u32 *cells, in uptr first, in uptr end) {
    uptr i = first;
    while (i < end) {
        cells[i] = 1u32 + cells[i];
        ++i;
    }
    cells[i] = 37u32;
    return (u32)i;
}

// The quotient crosses the back edge, while the count reaches the padding
// loop on exit. The two paths have different live registers.
[[noinline]] global u32 encode_digits(in u8 *scratch, in u32 value,
                                      in u32 width) {
    u32 used = 0u32;
    do {
        scratch[used] = (u8)(1u32 + value % 10u32);
        value = value / 10u32;
        ++used;
    } while (value != 0u32);
    while (used < width) scratch[used++] = 1u8;
    u32 hash = used;
    for (u32 i = 0u32; i < used; ++i) {
        hash = (hash << 3) ^ scratch[i];
    }
    return hash;
}

global i32 test_entry() {
    struct Sample full[5] = {{3, 2}, {9, 4}, {2, 8}, {1, 16}, {0, 32}};
    if (walk_back(full, 4, 10) != 30 || full[0].data != 30 ||
        full[1].data != 2 || full[2].data != 4 ||
        full[3].data != 8 || full[4].data != 16) return 1;
    struct Sample partial[5] = {{3, 2}, {9, 4}, {2, 8}, {1, 16}, {0, 32}};
    if (walk_back(partial, 4, 4) != 24 || partial[0].data != 2 ||
        partial[1].data != 4 || partial[2].data != 24 ||
        partial[3].data != 8 || partial[4].data != 16) return 2;
    if (walk_back(partial, 0, 10) != 0 || partial[0].data != 0 ||
        partial[1].data != 4) return 3;

    u32 cells[5] = {4, 8, 12, 16, 20};
    if (mark_exit(cells, 3, 2) != 3 || cells[0] != 4 ||
        cells[2] != 12 || cells[3] != 37) return 8;
    if (mark_exit(cells, 1, 3) != 3 || cells[0] != 4 ||
        cells[1] != 9 || cells[2] != 13 || cells[3] != 37) return 9;

    u8 digits[10];
    if (encode_digits(digits, 0u32, 0u32) != 9u32 || digits[0] != 1u8)
        return 4;
    if (encode_digits(digits, 3u32, 8u32) != 142905929u32 ||
        digits[0] != 4u8 || digits[7] != 1u8) return 5;
    if (encode_digits(digits, 10u32, 1u32) != 138u32 ||
        digits[0] != 1u8 || digits[1] != 2u8) return 6;
    if (encode_digits(digits, 4294967295u32, 10u32) != 3124963485u32 ||
        digits[0] != 6u8 || digits[9] != 5u8) return 7;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
