// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef struct { u32 code, r, g, b; } Color;
typedef struct { Color *data; i32 size; } Palette;
static Color alternate[4] = {{40}, {50}, {60}, {70}};

[[noinline]] global u32 change(Palette *p, u32 value) {
    if (value == 3) {
        p->data = alternate;
        p->size = 3;
    }
    return value;
}

[[noinline]] global u32 total(Palette *p) {
    u32 sum = 0;
    for (i32 j = 0; j < p->size; ++j) sum += change(p, p->data[j].code);
    return sum;
}

[[noinline]] global bool one_bit(u8 x) { return 7 == x || x == 135; }
[[noinline]] global bool exclusions(i32 x) { return x != -1 && 2147483647 != x; }
[[noinline]] global bool separate(u32 x) { return x == 12 || x == 23; }
[[noinline]] global u32 scan(const u8 *p) {
    u32 n = 0;
    while (p[n] && p[n] != 16 && p[n] != 75) ++n;
    return n;
}

[[noinline]] global i32 follow(const i32 *p, i32 tag, u32 n) {
    while (tag >= 0 && n > 0) {
        tag = p[tag];
        --n;
    }
    return tag;
}

[[noinline]] global u32 prefixes(const u8 *bytes, uptr start, const i32 *positions,
                                u32 count, u32 limit) {
    u32 total = 0;
    if (limit > 48) limit = 48;
    for (u32 i = 0; i < count; ++i) {
        i32 k = positions[i];
        if (k < 0) continue;
        u32 j = 0;
        while (j < limit && bytes[start + j] == bytes[(u32)k + j]) ++j;
        total += j;
    }
    return total;
}

[[noinline]] global void paint(u32 *buffer) {
    for (uptr i = 0; i != 257; ++i) buffer[i] = 0x25162738u32;
}

[[noinline]] global u32 assemble(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

[[noinline]] global u64 little(const u8 *p) {
    return (u64)p[0] | ((u64)p[1] << 8) | ((u64)p[2] << 16) | ((u64)p[3] << 24) |
           ((u64)p[4] << 32) | ((u64)p[5] << 40) | ((u64)p[6] << 48) | ((u64)p[7] << 56);
}

[[noinline]] global u32 observed(const volatile u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

[[noinline]] global u32 changed(u8 *p, u8 *q) {
    u32 first = (u32)p[0] << 24;
    *q = 33;
    return first | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}

// A signed step can point back to an earlier element. A full-width
// offset must retain its high bits even when all test inputs are small.
typedef struct { u32 id; i32 step; u32 seen; } Cell;
[[noinline]] global const Cell *relative(const Cell *base, i32 index) {
    return base + index;
}
[[noinline]] global const Cell *absolute(const Cell *base, u32 index) {
    return base + index;
}
[[noinline]] global const Cell *wide(const Cell *base, i64 index) {
    return base + index;
}

#ifdef LARGE_STRIDES
// Only the pointer is passed. The element sizes straddle the signed
// and unsigned limits for an extending multiply.
typedef struct { u8 data[2147483649u64]; } Big;
typedef struct { Big left; Big right; u8 data; } Bigger;
global Big *next_signed(Big *base, i32 index) { return base + index; }
global Big *next_unsigned(Big *base, u32 index) { return base + index; }
global Bigger *next_wide(Bigger *base, u32 index) { return base + index; }
#endif

static u32 dest[259];
global u32 test_entry() {
    Color local[4] = {{1}, {3}, {5}, {7}};
    Palette colors = {local, 4};
    if (total(&colors) != 64 || colors.size != 3) return 1;
    for (u32 i = 0; i < 256; ++i) {
        if (one_bit((u8)i) != (i == 7 ? (bool)1 : i == 135)) return 2;
        if (separate(i) != (i == 12 ? (bool)1 : i == 23)) return 3;
    }
    if (exclusions(-1) || exclusions(2147483647) || !exclusions(0) || !exclusions(-2)) return 4;
    u8 bytes[12] = {8, 23, 8, 23, 9, 16, 75, 8, 23, 8, 0, 0};
    if (scan(bytes) != 5 || scan(bytes + 6) || scan(bytes + 7) != 3) return 5;
    i32 tags[4] = {2, -1, 3, 1};
    if (follow(tags, 0, 3) != 1 || follow(tags, 0, 6) != -1 ||
        follow((const i32 *)0, 0, 0) || follow((const i32 *)0, -1, 1) != -1) return 6;
    i32 offsets[4] = {2, -1, 7, 0};
    if (prefixes(bytes, 0, offsets, 4, 4) != 9 ||
        prefixes(bytes, 0, offsets, 4, 2) != 6 ||
        prefixes((const u8 *)0, 5, offsets, 4, 0)) return 7;
    dest[0] = 9;
    dest[258] = 13;
    paint(dest + 1);
    if (dest[0] != 9 || dest[258] != 13) return 8;
    for (u32 k = 1; k <= 257; ++k)
        if (dest[k] != 0x25162738u32) return 9;
    if (assemble(bytes + 1) != 0x17081709u32) return 10;
    if (little(bytes + 1) != 0x17084b1009170817u64) return 11;
    if (observed(bytes + 1) != 0x17081709u32) return 12;
    if (changed(bytes, bytes) != 0x08170817u32 ||
        changed(bytes, bytes + 1) != 0x21210817u32) return 13;
    Cell cells[4] = {{5, 3}, {7, -1}, {11, 0}, {13, -2}};
    const Cell *here = absolute(cells, 3);
    if (here->id != 13 || relative(here, here->step)->id != 7 ||
        relative(cells, cells[0].step) != here || wide(here, -3) != cells) return 14;
    return 0;
}

global u32 test_main() { return test_entry(); }
