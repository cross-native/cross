// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The dynamic cell separates a short scalar prefix from twelve constants.
// Two packs reduce text but need new 32- and 16-byte literal-pool entries.
global void initialize(in f32* dst, in f32 dynamic) {
    dst[0] = 1.25f32;
    dst[1] = -0.25f32;
    dst[2] = 0.0f32;
    dst[3] = dynamic;
    dst[4] = -0.25f32;
    dst[5] = 1.25f32;
    dst[6] = 0.0f32;
    dst[7] = 0.0f32;
    dst[8] = 0.0f32;
    dst[9] = 0.0f32;
    dst[10] = 1.0f32;
    dst[11] = 0.0f32;
    dst[12] = 0.0f32;
    dst[13] = 0.0f32;
    dst[14] = 0.0f32;
    dst[15] = 1.0f32;
}
