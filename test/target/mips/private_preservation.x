// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 offset;
global volatile u32 observations;

[[noinline, weak]] global u32 pulse(u32 value) {
    observations += 1;
    return 5 * value + offset;
}

[[noinline]] static u32 hot_tile(u32 *row, u32 step) {
    u32 cell = row[(step ^ 2) & 3], ledge = row[5];
    return (cell + ledge + step) ^ pulse(row[6]);
}

[[noinline]] static u32 shared_tile(u32 *row, u32 step) {
    if (step & 1) return row[2];
    u32 cell = row[(step + 1) & 3], gutter = row[7];
    return (cell ^ pulse(row[5])) + gutter + step;
}

[[noinline]] static u32 rare_tile(u32 *row, u32 step) {
    u32 cell = row[(step + 3) & 3], edge = row[8] - step;
    return (cell + pulse(row[4])) ^ edge;
}

[[noinline]] global u32 collect_hot(u32 *row, u32 count, u32 total) {
    u32 left = row[0], right = row[1], filter = row[2], top = row[3], bottom = row[4];
    for (u32 step = 0; step < count; ++step)
        total += (hot_tile(row, step) ^ left) + ((step + right) & filter) + top - bottom;
    return total;
}

[[noinline]] global u32 collect_shared(u32 *row, u32 count, u32 total) {
    u32 left = row[0], right = row[1], filter = row[2], top = row[3], bottom = row[4];
    for (u32 step = 0; step < count; ++step)
        total += (shared_tile(row, step) ^ left) + ((step + right) & filter) + top - bottom;
    return total;
}

[[noinline]] global u32 collect_rare(u32 *row, u32 step, u32 initial) {
    if (step != 6) return initial;
    u32 a = row[0], b = row[1], c = row[2], d = row[3], e = row[4];
    u32 first = rare_tile(row, step);
    u32 second = shared_tile(row, step);
    return (first + initial) ^ (second + a + b + c + d + e);
}

[[noinline]] static u32 count_depth(u32 depth, u32 weight) {
    if (depth == 0) return weight;
    return count_depth(depth - 1, weight + 2) + weight * depth;
}

[[noinline]] static u32 via_pointer(u32 *row, u32 step) {
    return pulse(row[step & 3]) + row[8] + step;
}

global u32 (*volatile tile_route)(u32 *, u32) = via_pointer;

global i32 test_entry() {
    u32 row[9] = { 6, 9, 12, 15, 18, 21, 24, 27, 30 };
    offset = 7;
    observations = 0;
    if (collect_hot(row, 0, 16) != 16 || collect_hot(row, 11, 16) != 1031 ||
        observations != 11) return 1;
    if (collect_shared(row, 8, 16) != 728 || observations != 15) return 2;
    if (collect_rare(row, 5, 10) != 10 || observations != 15 ||
        collect_rare(row, 6, 10) != 160 || observations != 17) return 3;
    if (count_depth(5, 11) != 226) return 4;
    if (tile_route != via_pointer || tile_route(row, 4) != 71 ||
        via_pointer(row, 7) != 119 || observations != 19) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
