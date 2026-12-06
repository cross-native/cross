// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline]]
global void fill_gaps(in i32 *cells, in i32 size, in i32 cutoff) {
    for (i32 k = 1; k < size; ++k) {
        i32 *at = cells + k;
        i32 fill = *at ^ cutoff;
        for (i32 left = k - 1; left >= 0; --left) {
            i32 old = at[-1];
            if (old >= cutoff) break;
            *at = old;
            --at;
        }
        *at = fill;
    }
}

struct Samples {
    i32 size;
    f32 *base;
};

[[runtime_only, noinline]]
global void measure_samples(in struct Samples **blocks, in i32 *modes,
                            in i32 groups, in f32 *scratch, in f32 *results) {
    for (i32 group = 0; group < groups; ++group) {
        f32 sum = 11.0f32;
        i32 mode = modes[group];
        if (mode == 1) {
            sum = scratch[group] + 2.0f32;
        } else if (mode == 2) {
            i32 len = blocks[group][0].size;
            f32 *at = blocks[group][0].base;
            sum = 0.0f32;
            i32 offset = 0;
            while (offset < len) {
                f32 first = at[0];
                f32 second = at[1];
                if (first > 0.0f32) sum += first;
                if (second > 1.0f32) sum -= second;
                offset += 1;
                at += 2;
            }
        }
        results[group] = sum;
    }
}

global i32 test_entry() {
    i32 cells[4] = {1, 2, 9, 4};
    fill_gaps(&cells[0], 4, 6);
    if (cells[0] != 15 || cells[1] != 2 ||
        cells[2] != 4 || cells[3] != 1) return 1;
    cells[0] = 12;
    cells[1] = 2;
    fill_gaps(&cells[0], 2, 6);
    if (cells[0] != 12 || cells[1] != 4) return 2;
    fill_gaps(&cells[0], 1, 6);
    if (cells[0] != 12) return 3;

    f32 values[4] = {3.0f32, 2.0f32, -4.0f32, 4.0f32};
    struct Samples populated;
    populated.size = 2;
    populated.base = &values[0];
    struct Samples empty;
    empty.size = 0;
    empty.base = 0;
    struct Samples *blocks[4] = {&empty, &empty, &empty, &populated};
    i32 modes[4] = {0, 1, 2, 2};
    f32 scratch[4] = {0.0f32, 6.0f32};
    f32 output[4];
    measure_samples(&blocks[0], &modes[0], 4, &scratch[0], &output[0]);
    if (output[0] != 11.0f32 || output[1] != 8.0f32 ||
        output[2] != 0.0f32 || output[3] != -3.0f32) return 4;

    // A rotated latch may return through either bounds test. Leave both
    // canaries in place when the inner loop stops at its first element,
    // midway through the array, or after shifting the whole prefix.
    const i32 expected[5][5] = {
        {12, 10, 11, 12, 13}, {11, 12, 13, 4, 1}, {10, 12, 13, 4, 1},
        {10, 11, 13, 4, 1}, {10, 11, 12, 4, 1}
    };
    for (i32 barrier = 0; barrier <= 4; ++barrier) {
        i32 row[7] = {99, 1, 2, 3, 4, 5, 101};
        row[1 + barrier] = 12;
        fill_gaps(&row[1], 5, 8);
        if (row[0] != 99 || row[6] != 101) return 5;
        for (i32 i = 0; i < 5; ++i) if (row[1 + i] != expected[barrier][i]) return 6;
    }
    measure_samples((struct Samples **)1uptr, (i32 *)1uptr, -1,
                    (f32 *)1uptr, (f32 *)1uptr);
    return 0;
}
