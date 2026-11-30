// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 convert(in const f32 *left, in const f32 *right) {
    i32 sum = 0;
    for (u32 i = 0; i < 5; ++i) sum += (i32)left[i] + (i32)right[i];
    return sum;
}
