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

// The same two exits leave a use of the integer induction itself.
[[noinline]] global uptr walk_back_index(in struct Sample *samples, in uptr count,
                                        in u32 limit) {
    uptr i = count;
    while (i != 0 && samples[i - 1].key < limit) {
        samples[i].data = samples[i - 1].data;
        --i;
    }
    return i;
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

struct Row {
    u16 major;
    u8 minor;
    u8 tag;
    u16 payload;
    u16 extra;
};

static struct Row rows[12];

// A record with two-byte alignment and a key read from its merged image.
// Counts by how many places the records moved.
[[noinline]] global u32 order_rows(in u32 size) {
    u32 moved = 0;
    for (u32 next = 1; next < size; ++next) {
        struct Row saved = rows[next];
        u32 key = ((u32)saved.minor << 16) | (u32)saved.major;
        u32 at = next;
        while (at != 0 && (((u32)rows[at - 1].minor << 16) |
                           (u32)rows[at - 1].major) > key) {
            rows[at] = rows[at - 1];
            --at;
        }
        rows[at] = saved;
        moved += next - at;
    }
    return moved;
}

[[noinline]] global u32 affine_steps(in u32 seed) {
    u32 first = seed * 2246822519u32 + 1376312589u32;
    u32 second = first * 3266489917u32 + 668265263u32;
    return second * 374761393u32 + 1640531527u32;
}

[[noinline]] global u32 affine_observed(in u32 seed, out u32 first) {
    first = seed * 2246822519u32 + 1376312589u32;
    return first * 3266489917u32 + 668265263u32;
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

    struct Sample kept[5] = {{3, 2}, {9, 4}, {2, 8}, {1, 16}, {0, 32}};
    if (walk_back_index(kept, 4, 4) != 2 || kept[1].data != 4 ||
        kept[2].data != 8 || kept[4].data != 16) return 10;
    if (walk_back_index(kept, 4, 10) != 0 || kept[1].data != 2) return 11;
    if (walk_back_index(kept, 0, 10) != 0 || kept[1].data != 2) return 12;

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

    rows[0] = (struct Row){10, 1, 17, 101, 201};
    rows[1] = (struct Row){30, 0, 34, 102, 202};
    rows[2] = (struct Row){5, 1, 51, 103, 203};
    rows[3] = (struct Row){30, 0, 68, 104, 204};
    rows[4] = (struct Row){9, 2, 85, 105, 205};
    rows[5] = (struct Row){91, 3, 102, 106, 206};
    if (order_rows(0) != 0) return 12;
    if (rows[0].tag != 17 || rows[4].tag != 85) return 13;
    if (order_rows(5) != 4) return 12;
    if (rows[0].tag != 34 || rows[1].tag != 68 ||
        rows[2].tag != 51 || rows[3].tag != 17 ||
        rows[4].tag != 85 || rows[5].tag != 102 ||
        rows[0].payload != 102 || rows[1].extra != 204 ||
        rows[3].payload != 101 || rows[3].extra != 201) return 14;

    if (affine_steps(0) != 0x09560d0fu32 || affine_steps(1) != 0x7d6d08fau32 ||
        affine_steps(0xffffffffu32) != 0x953f1124u32 ||
        affine_steps(0x80000000u32) != 0x89560d0fu32) return 15;
    u32 intermediate;
    if (affine_observed(0xffffffffu32, intermediate) != 0x25b04cedu32 ||
        intermediate != 0xcc1d1296u32) return 16;
    return 0;
}

global i32 test_main() {
    return test_entry();
}
