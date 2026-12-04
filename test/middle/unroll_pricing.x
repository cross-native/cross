// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static const u32 successor[11] = {3, 7, 4, 8, 0, 9, 2, 5, 10, 6, 1};
static const f32 scale[4] = {1.0f32, 2.0f32, 4.0f32, 8.0f32};
static const f32 offset[4] = {0.25f32, 0.5f32, 0.75f32, 1.0f32};

[[noinline, runtime_only]] global u32 follow(in const u32 *next, in u32 trips) {
    u32 pos = 0;
    u32 sum = 0;
    for (u32 i = 0; i < trips; ++i) {
        pos = next[pos];
        sum += pos ^ i;
    }
    return sum;
}

[[noinline, runtime_only]] global u32 short_pair(in const u32 *left, in const u32 *right,
                                                 in const u32 *indices, in u32 trips) {
    if (trips > 3) return 0;
    u32 sum = 0;
    for (u32 i = 0; i < trips; ++i) {
        sum += left[indices[i]] + right[indices[i]];
    }
    return sum;
}

[[noinline, runtime_only]] global void project_lanes(in f32 *dst, in f32 x, in f32 y) {
    for (u32 i = 0; i < 4; ++i) {
        f32 t = (((x * offset[i] + scale[i]) / y - x) * y + x) / y;
        dst[i] = (t * y - x) / y + x;
    }
}

global i32 test_entry() {
    static const u32 sums[10] = {0, 3, 12, 20, 22, 25, 25, 40, 41, 51};
    static const u32 pairs[10] = {0, 16, 26, 26, 0, 0, 0, 0, 0, 0};
    for (u32 i = 0; i < 10; ++i) {
        if (follow(successor, i) != sums[i]) return 1;
        if (short_pair(successor, successor, successor, i) != pairs[i]) return 2;
    }
    f32 output[4];
    project_lanes(output, 4.0f32, 2.0f32);
    return output[0] != 1.0f32 || output[1] != 2.0f32 ||
           output[2] != 3.5f32 || output[3] != 6.0f32;
}
