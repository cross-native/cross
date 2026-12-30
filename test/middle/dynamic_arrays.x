// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Cell {
    u32 words[4];
};

struct Call {
    u8 count;
    u8 other;
};

[[noinline]] static void fill(u8 *at, uptr size, u8 value) {
    for (uptr i = 0; i < size; i++) at[i] = value;
}

[[noinline]] static u32 sum(const u8 *at, uptr size) {
    u32 total = 0;
    for (uptr i = 0; i < size; i++) total += at[i];
    return total;
}

[[noinline]] static void number(struct Cell *cells, u32 count) {
    for (u32 i = 0; i < count; i++) cells[i].words[3] = i;
}

// A nonzero byte counts at most 255 cells.
[[noinline]] global u32 few_cells(const struct Call *call) {
    u32 count = call->count;
    if (count == 0) return 0;
    struct Cell cells[count];
    number(cells, count);
    return cells[count - 1].words[3] + 1;
}

[[noinline]] global u32 few_bytes(const struct Call *call) {
    u32 count = call->count;
    if (count == 0) return 0;
    u8 bytes[count];
    fill(bytes, count, 1);
    return sum(bytes, count);
}

[[noinline]] global u32 any_cells(i32 count) {
    struct Cell cells[count];
    number(cells, (u32)count);
    return cells[count - 1].words[3] + 1;
}

[[noinline]] global u32 any_bytes(u32 count) {
    u8 bytes[count];
    fill(bytes, count, 1);
    return sum(bytes, count);
}

[[noinline]] global u32 wide_cells(i64 count) {
    struct Cell cells[count];
    number(cells, (u32)count);
    return cells[count - 1].words[3] + 1;
}

[[noinline]] global u32 narrow_bytes(i8 count) {
    u8 bytes[count];
    fill(bytes, (uptr)count, 1);
    return sum(bytes, (uptr)count);
}

// Several arrays, each released by its own block.
[[noinline]] global u32 nested(u32 rounds) {
    u32 total = 0;
    for (u32 i = 1; i <= rounds; i++) {
        u8 outer[i * 7];
        fill(outer, i * 7, 2);
        if ((i & 1) != 0) {
            u8 inner[i];
            fill(inner, i, 3);
            total += sum(inner, i);
        }
        total += sum(outer, i * 7);
    }
    return total;
}

[[noinline]] global u32 away(u32 x) { return x - 1 < 0x7fffffff ? 1 : 0; }
[[noinline]] global u32 five_away(u8 x) {
    u32 wide = x;
    return wide - 5 < 1000 ? 1 : 0;
}
[[noinline]] global u32 five_near(u8 x) {
    u32 wide = x;
    return wide - 5 >= 250 ? 1 : 0;
}

global i32 test_main() {
    struct Call call = {};
    for (u32 count = 0; count < 256; count++) {
        call.count = (u8)count;
        if (few_cells(&call) != count) return 1;
        if (few_bytes(&call) != count) return 2;
        if (five_away((u8)count) != (count >= 5 ? 1 : 0)) return 3;
        if (five_near((u8)count) != (count < 5 || count == 255 ? 1 : 0)) return 4;
    }
    const u32 sizes[12] = {1, 2, 192, 255, 256, 257, 1024, 4079, 4095, 4096, 4097, 12289};
    for (u32 i = 0; i < 12; i++) {
        if (any_cells((i32)sizes[i]) != sizes[i]) return 5;
        if (any_bytes(sizes[i]) != sizes[i]) return 6;
        if (wide_cells(sizes[i]) != sizes[i]) return 7;
    }
    if (narrow_bytes(1) != 1 || narrow_bytes(127) != 127) return 8;
    u32 total = 0;
    for (u32 i = 1; i <= 40; i++) total += i * 14 + ((i & 1) != 0 ? i * 3 : 0);
    if (nested(40) != total) return 9;
    if (away(0) != 0 || away(1) != 1 || away(0x7fffffff) != 1 || away(0x80000000) != 0 || away(0xffffffff) != 0) return 10;
    return 0;
}

global i32 test_entry() { return test_main(); }

// Each of these bounds stops the program.
global i32 test_bound() {
#if BOUND == 1
    any_cells(0);
#elif BOUND == 2
    any_cells(-1);
#elif BOUND == 3
    any_bytes(0);
#elif BOUND == 4
    wide_cells(0x100000001i64 << 28);
#elif BOUND == 5
    wide_cells(-0x100000000i64);
#elif BOUND == 6
    narrow_bytes(-128);
#elif BOUND == 7
    wide_cells(0x4000000000000001i64);
#endif
    return 0;
}
