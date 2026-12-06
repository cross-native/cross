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

global i32 test_entry() {
    // On every iteration the guard skips both the load and the store.
    if (gather(0x10000000u32, 32u32, 4u32) != 0) return 1;
    cells[3] = 7;
    if (gather(3, 1, 4) != 8 || cells[3] != 7) return 2;
    if (gather(3, 0, 1) != 0 || cells[3] != 0) return 3;
    return 0;
}
