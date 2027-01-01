// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Entry { i32 value; i32 next; i32 weight; };

global i32 data[80];
global i32 other[80];
global struct Entry entries[40];

// The loop does not change skip, so no pass has to add it.
[[noinline, runtime_only]] global i32 same(const i32 *a, const i32 *b, iptr from, iptr to, iptr skip) {
    i32 sum = 0;
    for (iptr i = from; i < to; ++i) sum += a[i + skip] ^ b[i + skip];
    return sum;
}

[[noinline, runtime_only]] global i32 narrow(const i32 *a, const i32 *b, i32 from, i32 to, i32 skip, i32 over) {
    i32 sum = 0;
    for (i32 i = from; i < to; ++i) sum += a[i + skip] ^ b[i + over];
    return sum;
}

// The varying part comes from memory.
[[noinline, runtime_only]] global i32 table(const u8 *codes, u32 count, i32 row) {
    i32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum = sum * 3 + data[codes[i] + row];
    return sum;
}

[[noinline, runtime_only]] global i32 back(const i32 *a, const u8 *codes, u32 count, iptr skip) {
    i32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum = sum * 3 + a[codes[i] - skip];
    return sum;
}

// Neighbors of one element, read and written.
[[noinline, runtime_only]] global void spread(i32 *a, const u8 *codes, u32 count, iptr row) {
    for (u32 i = 0; i < count; ++i) {
        const iptr at = codes[i] + row;
        a[at] += a[at - 1] + a[at + 1];
    }
}

[[noinline, runtime_only]] global i32 records(const struct Entry *list, const u8 *codes, u32 count, i32 row) {
    i32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum += list[codes[i] + row].value * list[codes[i] + row].weight;
    return sum;
}

// The sum is a value of its own as well.
[[noinline, runtime_only]] global i32 numbered(const i32 *a, const u8 *codes, u32 count, i32 row) {
    i32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum += a[codes[i] + row] ^ codes[i] + row;
    return sum;
}

// An unsigned sum can wrap before it becomes an index.
[[noinline, runtime_only]] global u32 wrapping(const i32 *a, u32 from, u32 count, u32 skip) {
    u32 sum = 0;
    for (u32 i = 0; i < count; ++i) sum = sum * 3 + (u32)a[from + i * 5 + skip];
    return sum;
}

// Rows of a square stored one after another.
[[noinline, runtime_only]] global u32 square(const i32 *a, i32 size) {
    u32 sum = 0;
    for (i32 row = 0; row < size; ++row)
        for (i32 column = 0; column < size; ++column)
            sum = sum * 3 + (u32)(a[row * size + column] - a[column * size + row]);
    return sum;
}

// The conditional entry skips both large bases. Both recur on either
// arm, with several accumulators live across a call.
struct Table { u8 prefix[70000]; u16 values[256]; u32 scores[256]; };
[[noinline, runtime_only]] global u32 adjust(u32 value) { return value * 3; }
[[noinline, runtime_only]]
global u32 distant(struct Table *t, const u8 *codes, u32 count, u32 sum) {
    u32 a = 0, b = 1, c = 2, d = 3, e = 4, f = 5;
    if (t->prefix[0]) return count;
    while (count) {
        u32 code = codes[--count];
        if (code & 1) sum += t->values[code] ^ t->scores[code];
        else t->values[code >> 1] = (u16)(sum + t->scores[code >> 1]);
        a = a * 3 + code;
        b = b * 5 + code;
        c = c * 7 + code;
        d = d * 9 + code;
        e = e * 11 + code;
        f = f * 13 + code;
        if (code == 255) sum = adjust(sum);
    }
    return sum + a + b + c + d + e + f;
}

// Two ways lead into the loop. What it does not change leaves it all the same.
[[noinline, runtime_only]]
global u32 joined(const u32 *a, const u32 *end, u32 key, u32 mode) {
    u32 sum = 0;
    if (mode == 3) {
        if (*a == 9) ++a;
        else sum = 7;
    }
    while (a < end - 3) {
        sum += *a * (key ^ mode);
        a += (sum & 3) + 1;
    }
    return sum;
}

static struct Table pages;

// The destination may read bytes written earlier in this walk.
[[noinline, runtime_only]]
global u8 *walk(u8 *dst, const u8 *src, u32 count) {
    if (count) {
        do *dst++ = *src++; while (--count);
    }
    return dst;
}

global i32 test_main() {
    const u32 words[] = { 9, 2, 5, 7, 1, 8, 3, 6, 4, 11, 13, 2 };
    if (joined(words, words + 12, 6, 3) != 35 || joined(words + 1, words + 12, 6, 3) != 102 ||
        joined(words, words + 12, 6, 1) != 140) return 14;
    u8 bytes[7] = {3, 5};
    if (walk(bytes, bytes, 0) != bytes) return 12;
    if (walk(bytes + 2, bytes, 5) != bytes + 7 || bytes[6] != 3 || bytes[5] != 5) return 13;
    const u8 codes[] = { 3, 9, 0, 27, 14, 14, 2, 31 };
    for (i32 i = 0; i < 80; i++) {
        data[i] = i * i - 7 * i;
        other[i] = 1000 - i * 13;
    }
    for (i32 i = 0; i < 40; i++) {
        entries[i].value = i * 5 - 60;
        entries[i].weight = 9 - i;
    }
    for (i32 skip = -9; skip < 12; skip += 5) {
        i32 sum = 0, mixed = 0;
        for (i32 i = 10; i < 40; i++) {
            sum += ((i + skip) * (i + skip) - 7 * (i + skip)) ^ (1000 - (i + skip) * 13);
            mixed += ((i + skip) * (i + skip) - 7 * (i + skip)) ^ (1000 - (i - 4) * 13);
        }
        if (same(data, other, 10, 40, skip) != sum || same(data, other, 10, 10, skip) != 0) return 1;
        if (narrow(data, other, 10, 40, skip, -4) != mixed || narrow(data, other, 7, 3, skip, 99) != 0) return 2;
    }
    for (i32 row = 0; row < 48; row += 7) {
        i32 sum = 0, reverse = 0, weighted = 0, counted = 0;
        for (u32 i = 0; i < 8; i++) {
            const i32 at = codes[i] + row, below = codes[i] + 48 - row;
            sum = sum * 3 + at * at - 7 * at;
            reverse = reverse * 3 + below * below - 7 * below;
            counted += at * at - 7 * at ^ at;
        }
        if (table(codes, 8, row) != sum || table(codes, 0, row) != 0) return 3;
        if (back(data + 48, codes, 8, row) != reverse) return 4;
        if (numbered(data, codes, 8, row) != counted) return 5;
        for (u32 i = 0; i < 3; i++) weighted += ((codes[i] + row / 2) * 5 - 60) * (9 - codes[i] - row / 2);
        if (records(entries, codes, 3, row / 2) != weighted) return 6;
    }
    u32 sum = 0;
    for (i32 i = 0; i < 6; i++) sum = sum * 3 + (u32)((i * 5 + 3) * (i * 5 + 3) - 7 * (i * 5 + 3));
    if (wrapping(data, 4294967290u32, 6, 9) != sum) return 7;
    sum = 0;
    for (i32 row = 0; row < 8; row++)
        for (i32 column = 0; column < 8; column++) sum = sum * 3 + (u32)(data[row * 8 + column] - data[column * 8 + row]);
    if (square(data, 8) != sum) return 8;
    spread(data + 5, codes, 8, 20);
    i32 check[80];
    for (i32 i = 0; i < 80; i++) check[i] = i * i - 7 * i;
    for (u32 i = 0; i < 8; i++) check[codes[i] + 25] += check[codes[i] + 24] + check[codes[i] + 26];
    for (i32 i = 0; i < 80; i++) if (data[i] != check[i]) return 9;
    const u8 keys[3] = {255, 4, 5};
    pages.prefix[0] = 1;
    if (distant(&pages, keys, 3, 2) != 3) return 10;
    pages.prefix[0] = 0;
    pages.values[5] = 9;
    pages.scores[5] = 7;
    pages.scores[2] = 3;
    if (distant(&pages, keys, 3, 2) != 23347 || pages.values[2] != 19) return 11;
    return 0;
}

global i32 test_entry() { return test_main(); }
