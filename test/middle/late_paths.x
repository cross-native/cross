// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// What only shows once loops test at their end and paths are apart: tests
// that the guard of a loop has decided, a loaded value that only one path
// into a join lacks, comparisons that branches of several blocks read, and
// stores whose values the join merges already. The expected values come from
// a C reference.

struct reader { u32 word; u32 count; const u8 *at; u32 fills; };
struct point { f32 x; f32 y; f32 z; };

[[noinline]] global void refill(struct reader *r) {
    while (r->count <= 24) {
        r->word |= (u32)*r->at++ << (24 - r->count);
        r->count += 8;
    }
    r->fills += 1;
}

// The count is known unless the reader was refilled.
[[noinline]] global u32 take(struct reader *r, u32 n) {
    if ($::expect(r->count < 16, 0)) refill(r);
    u32 left = r->count - n;
    u32 bits = r->word >> (32 - n);
    r->word <<= n;
    r->count = left;
    return bits;
}

[[noinline]] static void limit(u32 n) {
    if (n > 24) $::trap();
}

// The call writes nothing but may not return, so the count is not loaded
// before it.
[[noinline]] global u32 checked(struct reader *r, u32 n) {
    if ($::expect(r->count < 16, 0)) refill(r);
    limit(n);
    return r->count - n;
}

// A size of one passes neither loop, and the guard of the second one is
// known where the first one ends.
[[noinline]] global void pack(u8 *to, u32 n, i32 size, i32 fill) {
    to[0] = (u8)n;
    for (i32 i = 1; i < size; ++i) {
        n >>= 8;
        to[i] = (u8)n;
    }
    if (fill != 0 && size > 4)
        for (i32 i = 4; i < size; ++i) to[i] = 0xff;
}

// Both loops end at the same bound.
[[noinline]] global u32 runs(const u8 *from, u32 n) {
    u32 i = 0;
    u32 hash = 0;
    while (i < n) {
        u8 value = from[i++];
        u32 count = 1;
        while (i < n && count < 5 && from[i] == value) {
            ++i;
            ++count;
        }
        hash = hash * 31 + count * 256 + value;
    }
    return hash;
}

// The loop keeps the two branches on one test apart.
[[noinline]] global i32 between(f32 x, f32 low, const i32 *at, i32 n) {
    i32 sum = 0;
    bool under = x < low;
    if (under) sum = 5;
    for (i32 i = 0; i < n; ++i) sum = sum * 3 + at[i];
    return under ? sum * at[0] : sum - at[1];
}

[[noinline]] global i32 ordered(i32 x, i32 low, const i32 *at, i32 n) {
    i32 sum = 0;
    bool under = x < low;
    if (under) sum = 5;
    for (i32 i = 0; i < n; ++i) sum = sum * 3 + at[i];
    if (under) return sum * at[0];
    return sum - at[1];
}

// The nearest of the points that lie within reach, from either side.
[[noinline]] global u32 nearest(const struct point *at, u32 n, const struct point *to, f32 reach, struct point *found) {
    u32 hits = 0;
    for (u32 i = 0; i < n; ++i) {
        struct point p;
        if (i & 1) {
            p.x = at[i].x + 1.0f32;
            p.y = at[i].y + 2.0f32;
            p.z = at[i].z + 3.0f32;
        } else {
            p.x = at[i].x - 1.0f32;
            p.y = at[i].y - 2.0f32;
            p.z = at[i].z - 3.0f32;
        }
        f32 dx = to->x - p.x;
        if (reach < dx) continue;
        f32 dy = to->y - p.y;
        if (reach < dy) continue;
        f32 dz = to->z - p.z;
        if (reach < dz) continue;
        *found = p;
        ++hits;
    }
    return hits;
}

// Tests of one word on paths that the loop separates.
[[noinline]] global u32 flags(u32 word, const u32 *more, u32 n) {
    u32 seen = 0;
    for (u32 i = 0; i < n; ++i) {
        if (word & 0x200000) seen += 3;
        else if (word & 0x8000000) seen += 3;
        else seen ^= more[i];
        word = word * 5 + more[i];
    }
    return seen;
}

global u32 test_entry() {
    u8 bytes[24];
    for (u32 i = 0; i < 24; ++i) bytes[i] = (u8)(i * 37 + (i >> 2));
    struct reader r = { 0, 0, bytes, 0 };
    u32 h = 7;
    for (u32 i = 0; i < 20; ++i) h = h * 31 + take(&r, 1 + i % 7);
    h = h * 31 + checked(&r, 3);
    h = h * 31 + r.fills;
    for (i32 size = 1; size < 8; ++size)
        for (i32 fill = 0; fill < 2; ++fill) {
            u8 to[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
            pack(to, 0x89abcdef, size, fill);
            for (u32 i = 0; i < 8; ++i) h = h * 31 + to[i];
        }
    const u8 text[20] = { 3, 3, 3, 1, 1, 1, 1, 1, 1, 1, 9, 8, 8, 7, 7, 7, 7, 7, 7, 7 };
    for (u32 n = 0; n <= 20; ++n) h = h * 31 + runs(text, n);
    const i32 terms[4] = { 7, -5, 11, 2 };
    for (i32 i = 0; i < 9; ++i) {
        h = h * 31 + (u32)between((f32)i, 4.0f32, terms, i % 5);
        h = h * 31 + (u32)ordered(i, 4, terms, i % 5);
    }
    struct point points[6];
    for (u32 i = 0; i < 6; ++i) {
        points[i].x = (f32)(i * 3);
        points[i].y = (f32)(i * 5 % 7);
        points[i].z = (f32)(i * 2);
    }
    const struct point to = { 6.0f32, 4.0f32, 5.0f32 };
    for (i32 reach = 0; reach < 9; reach += 2) {
        struct point found = { 1.0f32, 2.0f32, 3.0f32 };
        h = h * 31 + nearest(points, 6, &to, (f32)reach, &found);
        h = h * 31 + (u32)(i32)(found.x * 4.0f32 + found.y * 2.0f32 + found.z);
    }
    const u32 more[5] = { 0x1234567, 0x89abcdef, 0x55555555, 0xaaaaaaaa, 0x200001 };
    for (u32 n = 0; n <= 5; ++n) h = h * 31 + flags(0x208000 * n, more, n);
    return h != 293386393;
}

global u32 test_main() { return test_entry(); }
