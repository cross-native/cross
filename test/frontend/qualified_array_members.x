// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef i16 Tile[2][3];
typedef i16 Row[3];
struct Layout { Tile cells; i16 limits[2][3]; };

[[noinline]] global i32 read_cells(const volatile struct Layout *layout, const Tile *tiles) {
    const volatile i16 (*a)[3] = layout->cells;
    const volatile Row *b = (*layout).limits;
    const i16 (*c)[3] = *tiles;
    return a[1][0] + b[0][2] + c[1][1];
}

global const struct Layout calibration = { .cells = { { 1, 3, 5 }, { 2, 4, 6 } } };
typedef const i16 (*ReadRow)[3];
static i16 read_static<ReadRow R>() { return R[1][2]; }

global i32 test_entry() {
    struct Layout data = { { { 1, 2, 3 }, { 4, 5, 6 } }, { { 7, 8, 9 }, { 10, 11, 12 } } };
    return read_cells(&data, &data.cells) != 18 || read_static::<&calibration.cells[0]>() != 6;
}

global i32 test_main() { return test_entry(); }
