// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Records of two registers that a call returns, a local whose address
// escapes keeps, and the caller returns in turn.
struct cells { uptr value; iptr kind; };

struct cells make_cells(void *from);
void read_cells(const struct cells *cells);
void take_cells(struct cells cells);

// The result is stored, tested and returned on one path.
global struct cells keep_result(void *from, u32 again) {
    struct cells cells = make_cells(from);
    if (cells.kind == 6) return cells;
    read_cells(&cells);
    if (again) cells = make_cells(&cells);
    read_cells(&cells);
    return cells;
}

// A copy that is both passed and returned.
global struct cells pass_and_return(const struct cells *from) {
    struct cells cells = *from;
    read_cells(&cells);
    take_cells(cells);
    return cells;
}

// Only the return reads the result.
global struct cells forward_result(void *from) { return make_cells(from); }
