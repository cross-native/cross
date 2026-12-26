// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Chunk { u32 words[1800]; };
global struct Chunk source;

[[noinline]] global u32 bump(inout u32 cell) {
    cell += 7;
    return cell;
}

[[noinline]] global u32 wide_locals(in u32 a, in u32 b, in u32 c, in u32 d,
                                  in u32 e, in u32 f, in u32 g, in u32 h,
                                  in u32 i, in u32 j) {
    volatile u32 area[10000];
    area[0] = a;
    area[9999] = j;
    u32 other = area[9999];
    u32 updated = bump(other);
    return area[0] + other + updated + b + c + d + e + f + g + h + i;
}

[[noinline]] global u32 finish(in u32 value) {
    return value ^ 42;
}

[[noinline]] global u32 wide_tail(in u32 value) {
    volatile u32 area[10000];
    area[9999] = value;
    return finish(area[9999]);
}

[[noinline]] global u32 read_chunks(in struct Chunk a, in struct Chunk b,
                                   in struct Chunk c, in struct Chunk d,
                                   in struct Chunk e, in u32 tag) {
    return a.words[0] + b.words[0] + c.words[0] + d.words[0] +
           e.words[1799] + tag;
}

[[noinline]] global u32 wide_outgoing(in u32 tag) {
    return read_chunks(source, source, source, source, source, tag);
}

[[noinline]] global u32 wide_dynamic_outgoing(in u32 count) {
    volatile u32 dynamic[count];
    dynamic[count - 1] = 6;
    u32 result = read_chunks(source, source, source, source, source, 3);
    return result + dynamic[count - 1];
}

struct words { u32 a[12]; };

// Copy a record between slots beyond the signed displacement range.
[[noinline]] global u32 far_copy(in u32 k) {
    // With a dynamic frame the slot offsets may still be unknown
    // when the copy is split.
    volatile u32 dynamic[k];
    dynamic[0] = k;
    volatile u32 area[10000];
    area[9999] = k;
    struct words a = {};
    a.a[0] = k + 2;
    a.a[1] = k + 3;
    a.a[10] = k + 5;
    struct words b = a;
    return b.a[0] + b.a[1] + b.a[10] + area[9999] + dynamic[0];
}

global struct words item;

// The global address must survive every store to the distant home.
[[noinline]] global u32 far_global(in u32 k) {
    volatile u32 area[10000];
    area[9999] = k;
    struct words a = item;
    return a.a[0] + a.a[1] + a.a[10] + area[9999];
}

global i32 test_entry() {
    item.a[0] = 3;
    item.a[1] = 5;
    item.a[10] = 7;
    if (far_global(1) != 16) return 6;
    if (far_copy(1) != 15) return 5;
    if (wide_locals(1, 2, 3, 4, 5, 6, 7, 8, 9, 10) != 79) return 1;
    if (wide_tail(43) != 1) return 2;
    source.words[0] = 10;
    source.words[1799] = 20;
    if (wide_outgoing(3) != 63) return 3;
    if (wide_dynamic_outgoing(4) != 69) return 4;
    return 0;
}
