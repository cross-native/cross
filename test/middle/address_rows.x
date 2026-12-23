// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Rows of a table whose start is known only at run time.
[[noinline]] global u32 row_sum(in const u32 *table, u32 row, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += table[row + i];
    return sum;
}

[[noinline]] global void row_product(in u32 *to, in const u32 *from, u32 a, u32 b, u32 factor) {
    for (u32 i = 0u32; i < 8u32; ++i) to[8u32 * a + i] += factor * from[8u32 * b + i];
}

// The sum wraps back into the table.
[[noinline]] global u32 wrapped(in const u32 *table, u32 before, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum = sum * 3u32 + table[before + (i + 5u32)];
    return sum;
}

[[noinline]] global u32 quads(in const u32 *table, u32 row, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < 4u32 * n; i += 4u32)
        sum += table[row + i] - table[row + i + 1u32] * 2u32 + table[row + i + 2u32] * 4u32 - table[row + i + 3u32];
    return sum;
}

// No pass reaches the next one's first element.
[[noinline]] global u32 every_third(in const u32 *table, u32 row) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < 12u32; i += 3u32) sum = sum * 5u32 + table[row + i + 1u32];
    return sum;
}

[[noinline]] global u32 backward(in const u32 *table, u32 row, u32 n) {
    u32 sum = 0u32;
    for (u32 i = n; i-- > 0u32;) sum = sum * 3u32 + table[row + i];
    return sum;
}

// The index and the address are read after either exit.
[[noinline]] global u32 find(in const u32 *table, u32 row, u32 n, u32 key) {
    u32 i = 0u32;
    while (i < n && table[row + i] != key) ++i;
    return i * 100u32 + table[row + i];
}

[[noinline]] global void insert(in i32 *row, i32 count) {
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

// The same base with and without a row, and bytes.
[[noinline]] global u32 against_first(in const u32 *table, in const u8 *bytes, u32 row, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum += table[i] * table[row + i] + bytes[row + i];
    return sum;
}

[[noinline]] global uptr wide_row(in const u32 *table, uptr row, uptr n) {
    uptr sum = 0;
    for (uptr i = 0; i < n; ++i) sum = sum * 2 + table[row + i];
    return sum;
}

[[noinline]] global void transpose(in u32 *to, in const u32 *from, u32 width, u32 height) {
    for (u32 y = 0u32; y < height; ++y)
        for (u32 x = 0u32; x < width; ++x) to[x * height + y] = from[y * width + x];
}

// Elements that no pass reads lie between those of two passes. The last
// step may leave the object.
[[noinline]] global u32 every_second(in const u32 *table, u32 n) {
    u32 sum = 0u32;
    for (u32 i = 0u32; i < n; ++i) sum = sum * 3u32 + table[2u32 * i];
    return sum;
}

[[noinline]] global u32 fourth_down(in const u32 *table, u32 n) {
    u32 sum = 0u32;
    for (u32 i = n; i-- > 0u32;) sum = sum * 3u32 + table[4u32 * i + 3u32];
    return sum;
}

[[noinline]] global void spread(in u32 *to, in const u32 *from, u32 n) {
    for (u32 i = 0u32; i < n; ++i) if (from[i] != 0u32) to[3u32 * i + 1u32] = from[i];
}

// A signed loop that runs no pass may start past its end.
[[noinline]] global i32 signed_sum(in const i32 *from, i32 n) {
    i32 sum = 0;
    for (i32 i = 0; i < n; ++i) sum += from[i];
    return sum;
}

[[noinline]] global i32 signed_between(in const i32 *from, i32 first, i32 n) {
    i32 sum = 0;
    for (i32 i = first; i < n; ++i) sum = sum * 3 + from[i];
    return sum;
}

[[noinline]] global i32 signed_pairs(i32 *to, in const i32 *from, i32 n) {
    i32 i = 1;
    for (; i < n; ++i) to[i] = from[i - 1] - from[i];
    return i;
}

[[noinline]] global i32 signed_down(in const i32 *from, i32 n) {
    i32 sum = 0;
    for (i32 i = n; i > 0; i -= 2) sum = sum * 3 + from[i];
    return sum;
}

global volatile u32 far = 0x40000000u32;

// The same sum with indices no loop computes.
u32 strided(in const u32 *table, u32 at, u32 step, u32 n) {
    return n == 0u32 ? 0u32 : strided(table, at, step, n - 1u32) * 3u32 + table[at + step * (n - 1u32)];
}

global u32 test_entry() {
    u32 table[64], other[64];
    u8 bytes[64];
    for (u32 i = 0u32; i < 64u32; ++i) {
        table[i] = i * i + 7u32;
        other[i] = 1000u32 + i;
        bytes[i] = (u8)(i * 3u32);
    }
    // An empty row may start anywhere.
    if (row_sum(table, far, 0u32) != 0u32 || backward(table, far, 0u32) != 0u32 ||
        wide_row(table, (uptr)far, 0) != 0 || quads(table, far, 0u32) != 0u32) return 1;
    if (row_sum(table, 40u32, 1u32) != 1607u32 || row_sum(table, 10u32, 5u32) != 765u32) return 2;
    row_product(other, table, 3u32, 1u32, 2u32);
    for (u32 i = 0u32; i < 64u32; ++i) {
        const u32 added = i >= 24u32 && i < 32u32 ? 2u32 * table[i - 16u32] : 0u32;
        if (other[i] != 1000u32 + i + added) return 3;
    }
    if (wrapped(table, 0u32 - 5u32, 4u32) != 310u32 || wrapped(table, 1u32, 2u32) != 185u32) return 4;
    if (quads(table, 2u32, 2u32) != 166u32) return 5;
    if (every_third(table, 1u32) != 2658u32) return 6;
    if (backward(table, 0u32, 4u32) != 562u32) return 7;
    if (find(table, 8u32, 10u32, 128u32) != 428u32 || find(table, 8u32, 10u32, 1u32) != 1331u32) return 8;
    i32 order[6] = {5, -2, 9, 0, 9, -7};
    insert(order, 6);
    if (order[0] != -7 || order[1] != -2 || order[2] != 0 || order[3] != 5 || order[4] != 9 || order[5] != 9) return 9;
    if (against_first(table, bytes, 3u32, 4u32) != 1390u32) return 10;
    if (wide_row(table, 2, 3) != 99) return 11;
    transpose(other, table, 5u32, 7u32);
    for (u32 y = 0u32; y < 7u32; ++y)
        for (u32 x = 0u32; x < 5u32; ++x) if (other[x * 7u32 + y] != table[y * 5u32 + x]) return 12;
    if (every_second(table, 32u32) != strided(table, 0u32, 2u32, 32u32) || every_second(table, 0u32) != 0u32) return 13;
    u32 expected = 0u32;
    for (u32 i = 64u32; i > 0u32; i -= 4u32) expected = expected * 3u32 + table[i - 1u32];
    if (fourth_down(table, 16u32) != expected || fourth_down(table, 1u32) != table[3]) return 14;
    table[5] = 0u32;
    for (u32 i = 0u32; i < 64u32; ++i) other[i] = 1u32;
    spread(other, table, 21u32);
    for (u32 i = 0u32; i < 64u32; ++i)
        if (other[i] != (i % 3u32 == 1u32 && i != 16u32 ? table[i / 3u32] : 1u32)) return 15;
    const i32 far_away = (i32)far;
    i32 differences[8] = {9, 9, 9, 9, 9, 9, 9, 9};
    if (signed_sum(order, 6) != 14 || signed_sum(order, 0) != 0 || signed_sum(order, -far_away) != 0) return 16;
    if (signed_between(order, 2, 5) != 24 || signed_between(order, 3, 3) != 0 || signed_between(order, 4, -5) != 0 ||
        signed_between(order, far_away, -far_away) != 0) return 17;
    if (signed_pairs(differences, order, 4) != 4 || signed_pairs(differences, order, 1) != 1 ||
        signed_pairs(differences, order, -far_away) != 1) return 18;
    if (differences[0] != 9 || differences[1] != -5 || differences[2] != -2 || differences[3] != -5 ||
        differences[4] != 9) return 19;
    if (signed_down(order, 5) != 94 || signed_down(order, 4) != 27 || signed_down(order, 0) != 0 ||
        signed_down(order, -far_away) != 0) return 20;
    return 0;
}
global u32 test_main() { return test_entry(); }
