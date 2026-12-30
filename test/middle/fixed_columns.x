// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Cell { u16 tag; i16 parts[3]; };

global i32 table[12][20];
global struct Cell cells[9][5];

// Each pass takes the same column of the next row.
[[noinline, runtime_only]] global i32 column(const i32 (*rows)[20], const i32 *weights, u32 which) {
    i32 sum = 0;
    for (u32 row = 0; row < 12; row++) sum += rows[row][which] * weights[row];
    return sum;
}

[[noinline, runtime_only]] global void multiply(const i32 (*a)[20], const i32 (*b)[20], i32 (*r)[20], i32 rows,
                                               i32 steps) {
    for (i32 row = 0; row < rows; row++)
        for (i32 which = 0; which < 20; which++) {
            i32 sum = 0;
            for (i32 step = 0; step < steps; step++) sum += a[row][step] * b[step][which];
            r[row][which] = sum;
        }
}

// Two columns of one row, one of them written.
[[noinline, runtime_only]] global void rotate(i32 (*rows)[20], u32 count, i32 p, i32 q) {
    for (u32 row = 0; row < count; row++) {
        const i32 x = rows[row][p], y = rows[row][q];
        rows[row][p] = x * 3 - y;
        rows[row][q] = y * 3 + x;
    }
}

// Rows from the last to the first, two at a time, with a neighbor column.
[[noinline, runtime_only]] global i32 backward(i32 which) {
    i32 sum = 0;
    for (i32 row = 11; row > 0; row -= 2) sum = sum * 5 + table[row][which + 1] - table[row - 1][which];
    return sum;
}

// A column inside a record of the row.
[[noinline, runtime_only]] global i32 parts(u32 which, u32 part, u32 count) {
    i32 sum = 0;
    for (u32 row = 0; row < count; row++) sum += cells[row][which].parts[part] ^ (i32)row;
    return sum;
}

// The loop can leave before its first access.
[[noinline, runtime_only]] global i32 search(const i32 (*rows)[20], u32 which, i32 wanted, u32 count) {
    for (u32 row = 0; row < count; row++) {
        if (rows[row][which] == wanted) return (i32)row;
    }
    return -1;
}

// The column changes with the row.
[[noinline, runtime_only]] global i32 diagonal(const i32 (*rows)[20], u32 start) {
    i32 sum = 0;
    for (u32 row = 0; row < 12; row++, start++) sum = sum * 3 + rows[row][start];
    return sum;
}

static i32 result[12][20];

global i32 test_main() {
    for (i32 row = 0; row < 12; row++)
        for (i32 which = 0; which < 20; which++) table[row][which] = row * 37 - which * which + 5;
    i32 weights[12];
    for (i32 row = 0; row < 12; row++) weights[row] = 7 - row;
    for (u32 which = 0; which < 20; which += 3) {
        i32 sum = 0;
        for (i32 row = 0; row < 12; row++) sum += (row * 37 - (i32)(which * which) + 5) * (7 - row);
        if (column(table, weights, which) != sum) return 1;
    }
    multiply(table, table, result, 12, 12);
    for (i32 row = 0; row < 12; row++)
        for (i32 which = 0; which < 20; which++) {
            i32 sum = 0;
            for (i32 step = 0; step < 12; step++)
                sum += (row * 37 - step * step + 5) * (step * 37 - which * which + 5);
            if (result[row][which] != sum) return 2;
        }
    i32 sum = 0;
    for (i32 row = 11; row > 0; row -= 2)
        sum = sum * 5 + (row * 37 - 16 + 5) - ((row - 1) * 37 - 9 + 5);
    if (backward(3) != sum) return 3;
    for (u32 row = 0; row < 9; row++)
        for (u32 which = 0; which < 5; which++)
            for (u32 part = 0; part < 3; part++) cells[row][which].parts[part] = (i16)(row * 100 + which * 10 + part);
    sum = 0;
    for (u32 row = 0; row < 9; row++) sum += (i32)(row * 100 + 42) ^ (i32)row;
    if (parts(4, 2, 9) != sum || parts(4, 2, 0) != 0) return 4;
    if (search(table, 2, 7 * 37 + 1, 12) != 7 || search(table, 2, 7 * 37 + 1, 7) != -1 ||
        search(table, 2, 1, 0) != -1) return 5;
    sum = 0;
    for (i32 row = 0; row < 12; row++) sum = sum * 3 + row * 37 - (row + 4) * (row + 4) + 5;
    if (diagonal(table, 4) != sum) return 6;
    rotate(table, 11, 6, 2);
    for (i32 row = 0; row < 12; row++) {
        const i32 x = row * 37 - 36 + 5, y = row * 37 - 4 + 5;
        if (table[row][6] != (row < 11 ? x * 3 - y : x) || table[row][2] != (row < 11 ? y * 3 + x : y)) return 7;
        if (table[row][5] != row * 37 - 25 + 5) return 8;
    }
    return 0;
}

global i32 test_entry() { return test_main(); }
