// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 cells[32];

[[noinline, runtime_only]]
global u32 gather(in u32 index, in u32 mask, in u32 count) {
    u32 sum = 0;
#ifdef FIXED_INDEX
    index = 3;
#endif
    for (u32 j = 0; j < count; ++j) {
        if ((mask & j) != 0u32) sum += cells[index];
        else if (j == mask) cells[index] = j;
        sum ^= j;
    }
    return sum;
}

global f32 float_cells[12];
[[noinline, runtime_only]]
global f32 gather_float(in u32 index, in u32 mask, in u32 count) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < count; ++i) {
        if (mask & i) sum += float_cells[index];
        else if (i == mask) float_cells[index] = 3.0f32;
    }
    return sum;
}

global i32 test_entry() {
    // On every iteration the guard skips both the load and the store.
    if (gather(0x10000000u32, 32u32, 4u32) != 0) return 1;
    cells[3] = 7;
    if (gather(3, 1, 4) != 8 || cells[3] != 7) return 2;
    if (gather(3, 0, 1) != 0 || cells[3] != 0) return 3;
    if (gather_float(0x10000000u32, 8, 4) != 0.0f32) return 4;
    float_cells[0] = 1.5f32;
    if (gather_float(0, 1, 4) != 3.0f32) return 5;
    if (gather_float(0, 0, 1) != 0.0f32 || float_cells[0] != 3.0f32) return 6;
    return 0;
}
