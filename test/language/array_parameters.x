// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef i32 (*reader)(const i32 []);
global i32 read_at(const i32 *values);
global i32 read_at(const i32 values[]) {
    if (sizeof(values) != sizeof(const i32 *)) return -1;
    return values[1];
}
[[noinline]] static i32 apply(reader read, const i32 values[1 + 1]) {
    return read(values);
}
[[noinline]] static i32 last(i32 rows[][3]) {
    if (sizeof(*rows) != 3uptr * sizeof(i32)) return -1;
    return rows[1][2];
}
[[noinline]] static i32 offset(i32 *pointers[]) {
    return pointers[1][0];
}
typedef i32 row[3];
typedef row matrix[2];
[[noinline]] static i32 qualified(const row a, volatile matrix b) {
    const i32 *first = a;
    volatile row *rows = b;
    return first[1] + rows[1][2];
}
global u32 test_entry() {
    i32 grid[2][3] = { { 7, 8, 9 }, { 10, 11, 12 } };
    i32 *table[2] = { grid[0], grid[1] };
    if (apply(read_at, table[0]) != 8) return 1;
    if (last(grid) != 12) return 2;
    if (offset(table) != 10) return 3;
    const row input = { 1, 2, 3 };
    volatile matrix values = { { 0, 1, 2 }, { 3, 4, 5 } };
    if (qualified(input, values) != 7) return 4;
    return 0;
}
global u32 test_main() { return test_entry(); }
