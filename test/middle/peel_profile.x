// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Two equal loops whose peeled copies add code: peel_profile.prof enters
// `often` ten thousand times and `rarely` once.
struct Cell { i32 height, slope, sum; };

global void often(inout struct Cell cells[4], in i32 step) {
    for (u32 i = 0; i < 4u32; i++) {
        cells[i].height += cells[i].slope * step;
        cells[i].sum ^= cells[i].height;
    }
}

global void rarely(inout struct Cell cells[4], in i32 step) {
    for (u32 i = 0; i < 4u32; i++) {
        cells[i].height += cells[i].slope * step;
        cells[i].sum ^= cells[i].height;
    }
}
