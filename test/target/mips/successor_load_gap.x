// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Three paths share the table lookup and its addition. The fourth path
// needs only the lookup. Both paths return to the same loop latch.
[[noinline, runtime_only]]
global u32 walk(in const u32 *path, in u32 steps, in u32 state) {
    u32 acc = 0u32;
    for (u32 i = 0u32; i < steps; ++i) {
        const u32 old = state;
        if (old == 0u32) acc += i;
        else if (old == 1u32) acc ^= 3u32;
        else if (old == 2u32) acc -= 2u32;
        else acc += 17u32;
        state = path[old];
        if (old != 2u32) acc += state;
    }
    return acc;
}

// After unrolling, the two arms of a floating-point branch can reach
// the same store. The taken arm skips the secondary jump and its slot.
global u32 checksum;
global u32 inputs[8];
global f64 cells[4][8];

[[noinline, runtime_only]]
global void fill_rows(u32 n, u32 m, f64 a, f64 b) {
    for (u32 i = 0; i < n; ++i) {
        for (u32 k = 0; k < m; ++k) checksum += inputs[k];
        for (u32 j = 0; j < 3; ++j) {
            cells[j][0] = 3.0;
            if (a < b) continue;
        }
    }
}

global i32 test_entry() {
    const u32 path[4] = { 3u32, 2u32, 0u32, 1u32 };
    if (walk(path, 0u32, 0u32) != 0u32) return 1;
    if (walk(path, 4u32, 0u32) != 22u32) return 2;
    if (walk(path, 4u32, 1u32) != 26u32) return 3;
    fill_rows(1, 1, -1.0, 2.0);
    if (cells[1][0] != 3.0) return 4;
    cells[1][0] = 0.0;
    fill_rows(1, 1, 2.0, -1.0);
    if (cells[1][0] != 3.0) return 5;
    return 0;
}
