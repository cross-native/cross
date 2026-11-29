// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct reading { f32 east; f32 north; f32 up; f32 weight; };

[[noinline, runtime_only]]
global i32 update_metrics(const struct reading *left, const struct reading *right,
                          i32 count, const struct reading *bias, f32 *totals) {
    f32 east = 0.0f32, north = 0.0f32, up = 0.0f32, weight = 0.0f32;
    i32 accepted = 0;
    for (i32 i = 0; i < count; ++i) {
        f32 x = left[i].east + bias->east - right[i].east;
        f32 y = left[i].north + bias->north - right[i].north;
        f32 z = left[i].up + bias->up - right[i].up;
        f32 limit = left[i].weight + right[i].weight;
        east += x;
        north += y;
        up += z;
        weight += limit;
        if (x < limit && y < limit && z < limit) ++accepted;
    }
    totals[0] = east;
    totals[1] = north;
    totals[2] = up;
    totals[3] = weight;
    return accepted;
}

global i32 test_entry() {
    const struct reading first[] = {{3.0f32, 5.0f32, 4.0f32, 3.0f32},
                                    {8.0f32, 4.0f32, 7.0f32, 1.0f32}};
    const struct reading second[] = {{1.0f32, 2.0f32, 4.0f32, 3.0f32},
                                     {3.0f32, 4.0f32, 5.0f32, 1.0f32}};
    const struct reading bias = {1.0f32, -2.0f32, 2.0f32, 0.0f32};
    f32 totals[4];
    if (update_metrics(first, second, 2, &bias, totals) != 1) return 1;
    if (totals[0] != 9.0f32 || totals[1] != -1.0f32 ||
        totals[2] != 6.0f32 || totals[3] != 8.0f32) return 2;
    return 0;
}
