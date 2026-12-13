// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global u32 opaque(in u32 value) { return value; }

global f32 weights[20];
global f32 readings[380];
global f32 totals[19];

[[noinline]] global void accumulate_columns() {
    for (u32 col = 0; col < 19u32; ++col) {
        f32 sum = 0.0f32;
        for (u32 k = 0; k < 20u32; ++k) {
            sum += weights[k] * readings[k * 19u32 + col];
        }
        totals[col] = sum;
    }
}

[[noinline]] global u32 paired_ranges(in const u16 *edges, in u32 rows,
                                     in const u32 *left, in const u16 *right) {
    u32 result = 0;
    for (u32 row = 0; row < rows; ++row) {
        u32 total = 0;
        for (u32 i = edges[row]; i < edges[row + 1u32]; ++i) {
            total += left[i] * right[i];
        }
        result = (result << 1) ^ total;
    }
    return result;
}

// A product on the nonempty edge also writes HI/LO on Release 2.
[[noinline]] global u32 scaled_sum(in u32 size, in u32 seed, in u32 x, in const u32 *p) {
    u32 result = seed;
    if (size != 0u32) {
        u32 factor = x * seed;
        u32 i = 0;
        do {
            result += p[i++] * factor;
        } while (i < size);
    }
    return result;
}

// The last loop starts with n == 2 on both paths out of the padding loop.
[[noinline]] global u32 fill_pair(in u8 *buf, in u32 value) {
    u32 n = 0;
    do {
        buf[n++] = (u8)(value & 7u32);
        value = (value & 63u32) >> 3;
    } while (value != 0u32);
    while (n < 2u32) buf[n++] = 0u8;
    u32 result = 0u32;
    while (n != 0u32) result = result * 11u32 + (u32)buf[--n];
    return result;
}

global u32 test_entry() {
    for (u32 k = 0; k < opaque(20u32); ++k) {
        weights[k] = (f32)(k + 1u32);
        for (u32 col = 0; col < opaque(19u32); ++col) {
            readings[k * 19u32 + col] = (f32)k - (f32)col;
        }
    }
    $::runtime(accumulate_columns());
    for (u32 col = 0; col < opaque(19u32); ++col) {
        if (totals[col] != 2660.0f32 - 210.0f32 * (f32)col) return 38u32;
    }
    const u16 edges[6] = {1, 3, 3, 0, 1, 4};
    const u32 left[4] = {2, 3, 5, 7};
    const u16 right[4] = {1, 4, 6, 8};
    if ($::runtime(paired_ranges(edges, 5u32, left, right)) !=
        ((42u32 << 4) ^ (2u32 << 1) ^ 98u32)) return 39u32;
    if ($::runtime(paired_ranges(edges, 0u32, left, right)) != 0u32) return 40u32;

    if ($::runtime(scaled_sum(4u32, 3u32, 5u32, left)) != 258u32) return 42u32;
    if ($::runtime(scaled_sum(0u32, 3u32, 5u32, left)) != 3u32) return 43u32;
    for (u32 v = 0; v < opaque(128u32); ++v) {
        u8 buf[2] = {99, 99};
        if ($::runtime(fill_pair(buf, v)) != (v & 7u32) + 11u32 * ((v >> 3) & 7u32))
            return 41u32;
    }
    return 0u32;
}

global u32 test_main() { return test_entry(); }
