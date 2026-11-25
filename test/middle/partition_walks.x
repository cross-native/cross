// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global i32 scan_left(in const i32 *row, i32 index, in i32 key) {
    while (row[index] > key) --index;
    return index;
}

[[noinline]] global i32 scan_right(in const i32 *row, i32 index, in i32 key) {
    while (row[index] < key) ++index;
    return index;
}

[[noinline]] global i32 span_between(in const i32 *row, i32 low, i32 high) {
    while (row[low] < 0) ++low;
    while (row[high] > 0) --high;
    return high - low;
}

[[noinline]] global i32 bounded_left(in const i32 *row, i32 index, in i32 limit) {
    while (index > limit && row[index] != 0) --index;
    return index;
}

[[noinline]] global i32 bounded_right(in const i32 *row, i32 index, in i32 limit) {
    while (index < limit && row[index] != 0) ++index;
    return index;
}

[[noinline]] global void insert_prefix(i32 *row, in i32 count) {
    for (i32 used = 1; used < count; ++used) {
        i32 value = row[used];
        i32 slot = used - 1;
        while (slot >= 0 && row[slot] > value) {
            row[slot + 1] = row[slot];
            --slot;
        }
        row[slot + 1] = value;
    }
}

[[noinline]] global u8 ring_forward(in const u32 *row, u8 index) {
    while (row[index] == 0u32) ++index;
    return index;
}
[[noinline]] global u8 ring_backward(in const u32 *row, u8 index) {
    while (row[index] == 0u32) --index;
    return index;
}

[[noinline]] global i32 narrow_forward(in const u32 *row, i8 cursor) {
    while (row[cursor] != 0u32) cursor = (i8)((i32)cursor + 1);
    return (i32)cursor;
}
[[noinline]] global i32 narrow_backward(in const u32 *row, i8 cursor) {
    while (row[cursor] != 0u32) cursor = (i8)((i32)cursor - 1);
    return (i32)cursor;
}

[[noinline]] global uptr wrap_forward(in const u32 *row, uptr cursor) {
    while (row[cursor] != 0u32) ++cursor;
    return cursor;
}
[[noinline]] global uptr wrap_backward(in const u32 *row, uptr cursor) {
    while (row[cursor] != 0u32) --cursor;
    return cursor;
}

struct pair { u32 upper; u32 lower; };
[[noinline]] global struct pair *emit_pairs(struct pair *dst, in const u8 *tag,
                                           in const u32 *words, in u32 count) {
    for (u32 i = 0u32; i < count; ++i) {
        u32 word = words[i];
        if (word != 0u32) {
            dst->upper = ((u32)tag[i] << 3u32) | 1u32;
            dst->lower = word;
            ++dst;
        }
    }
    return dst;
}

global u32 check_walks() {
    i32 row[7] = {-9, -7, -2, 0, 3, 7, 8};
    if (scan_left(row, 6, 0) != 3 || scan_right(row, 0, 3) != 4) return 1u32;
    if (scan_left(row, 0, 0) != 0 || scan_right(row, 6, 0) != 6) return 2u32;
    i32 gap[6] = {-2, 0, 0, 0, 2, 3};
    if (span_between(gap, 0, 5) != 2 || span_between(gap, 2, 1) != -1) return 13u32;
    if (bounded_left(row, 5, 0) != 3 || bounded_right(row, 2, 7) != 3) return 3u32;
    if (bounded_left(row, 6, 4) != 4 || bounded_right(row, 0, 2) != 2) return 4u32;
    if (bounded_left(row, -2147483647 - 1, -1) != -2147483647 - 1 ||
        bounded_right(row, 2147483647, 0) != 2147483647) return 5u32;
    i32 batch[7] = {13, 6, 4, -2, 6, -1, 14};
    insert_prefix(batch + 1, 0);
    if (batch[1] != 6) return 6u32;
    insert_prefix(batch + 1, 5);
    i32 expected[7] = {13, -2, -1, 4, 6, 6, 14};
    for (i32 i = 0; i < 7; ++i) if (batch[i] != expected[i]) return 7u32;
    u32 ring[258] = {};
    ring[0] = 1u32;
    ring[257] = 1u32;
    ring[2] = 1u32;
    if (ring_forward(ring + 1, (u8)254) != (u8)1) return 8u32;
    ring[2] = 0u32;
    ring[255] = 1u32;
    if (ring_backward(ring + 1, (u8)1) != (u8)254) return 9u32;
    // At either signed-byte limit, advancing a wider pointer would hit
    // a nonzero guard instead of the wrapped index's zero element.
    u32 signed_ring[260] = {};
    signed_ring[257] = signed_ring[258] = 1u32;
    if (narrow_forward(signed_ring + 130, (i8)127) != -128) return 14u32;
    signed_ring[1] = signed_ring[2] = 1u32;
    signed_ring[257] = 0u32;
    if (narrow_backward(signed_ring + 130, (i8)-128) != 127) return 15u32;
    u32 crossing[5] = {0u32, 1u32, 1u32, 1u32, 0u32};
    if (wrap_forward(crossing + 2, (uptr)-1) != (uptr)2 ||
        wrap_backward(crossing + 2, (uptr)1) != (uptr)-2) return 10u32;
    struct pair pairs[3] = {};
    u8 tag[3] = {21, 14, 7};
    u32 words[3] = {77u32, 0u32, 22u32};
    if (emit_pairs(pairs, tag, words, 0u32) != pairs) return 11u32;
    if (emit_pairs(pairs, tag, words, 3u32) != pairs + 2 ||
        pairs[0].upper != 169u32 || pairs[0].lower != 77u32 ||
        pairs[1].upper != 57u32 || pairs[1].lower != 22u32 ||
        pairs[2].upper != 0u32 || pairs[2].lower != 0u32) return 12u32;
    return 0u32;
}
