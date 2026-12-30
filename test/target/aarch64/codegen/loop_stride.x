// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct sample { i32 dx; i32 dy; i32 step; };

[[noinline, runtime_only]]
global const struct sample *walk(in const struct sample *origin, in u32 start, in i32 target) {
    const struct sample *point = origin + start;
    while (point->dx != target) {
        i32 step = point->step;
        if (step == 0) return (const struct sample *)0;
        point += step;
    }
    return point;
}

typedef i64 grid[27][17];

[[noinline, runtime_only]]
global void weighted(grid values, i64 *weights, i64 *result, i32 column) {
    *result = 0;
    for (i32 row = 0; row < 27; ++row)
        *result += values[row][column] * weights[row];
}

[[noinline, runtime_only]]
global void diagonal(grid values, i64 *result) {
    *result = 0;
    for (i32 row = 0; row < 17; ++row)
        *result += values[row][row];
}

global u32 test_main() {
    struct sample trail[4] = {{5, 0, 2}, {4, 0, 0}, {3, 1, 1}, {1, 2, -2}};
    if (walk(trail, 0, 5) != trail) return 1;
    if (walk(trail, 2, 4) != trail + 1) return 2;
    if (walk(trail, 0, 2) != (const struct sample *)0) return 3;
    grid data = {};
    i64 weights[27];
    for (i32 k = 0; k < 27; ++k) {
        data[k][13] = k + 1;
        weights[k] = 3;
    }
    i64 total;
    weighted(data, weights, &total, 13);
    if (total != 1134) return 4;
    diagonal(data, &total);
    if (total != 14) return 5;
    weighted(data, weights, &data[26][13], 13);
    if (data[26][13] != 4212) return 6;
    return 0;
}
