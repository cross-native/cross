// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A record of halfwords, chosen on three ways, crosses the join in pieces, some
// of them in floating registers. The frame reaches past 32 KB, so $at forms
// addresses and a cycle of these moves has no scratch register: what waits in
// memory is a word, of which a halfword reads the low half.
struct Row { u16 cells[9]; };
struct Grid { struct Row rows[3]; struct Row last; u16 more; };
struct Scale { f32 x; f32 y; f32 z; };
static struct Row copy[4];
static struct Grid empty[4];
static struct Scale scales[4];

[[noinline]] static u32 row_sum(const struct Row *row) { volatile u8 bytes[1]; bytes[0] = 1; return 21; }
[[noinline]] static u32 grid_sum(const struct Grid *grid) { volatile u8 bytes[1]; bytes[0] = 1; return 73 * 31 + (u32)grid->rows[0].cells[6]; }
[[noinline]] static struct Grid fresh(u32 x) {
    volatile u8 bytes[32700];
    bytes[0] = 1;
    struct Grid grid;
    grid.rows[0].cells[6] = (u16)x;
    return grid;
}
static struct Scale scale(u32 x) {
    struct Scale s;
    s.x = (f32)(i32)((x + 0) & 255);
    s.y = (f32)(i32)((x + 1) & 1023);
    s.z = (f32)(i32)((x + 2) & 4095);
    return s;
}
static struct Row middle(struct Grid grid, u32 x) { return grid.rows[1]; }
[[noinline]] static struct Scale second(u32 x, u32 y) { volatile u8 bytes[32700]; bytes[32699] = 1; return scales[1]; }

[[abi("o32"), noinline]] global u32 choose(u32 a, u32 b, u32 c) {
    volatile u8 bytes[32700];
    bytes[32699] = 1;
    u32 h = 1;
    for (u32 i = 0; i < 4; i++) scales[i] = scale(a * (i + 1) + b);
    struct Row row = middle(empty[2], a);
    struct Scale size = second(b, 1);
    struct Grid grid = (((u32)((u32)(i32)size.y) > 14691) ? empty[0]
                        : (((u32)(i32)size.y) ? (((u32)row.cells[8]) ? empty[0] : empty[2]) : fresh(b)));
    copy[1] = ((a) ? middle(empty[3], b) : grid.rows[0]);
    h = h * 7 + row_sum(&row);
    h = h * 7 + grid_sum(&grid);
    return h;
}

global i32 test_entry() {
    if (choose(0x80000000u32, 0xffffffffu32, 16) != 28 * 7 + 73 * 31 + 65535) return 1;
    return choose(3, 4, 5) != 28 * 7 + 73 * 31 ? 2 : 0;
}
