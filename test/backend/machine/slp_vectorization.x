// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline, link_name("slp_divisions")]]
global f64 slp_divisions(in f64 left, in f64 right) {
    f64 left_value = ((left / 2.0) + 1.0) / (left + 3.0);
    f64 right_value = ((right / 2.0) + 1.0) / (right + 3.0);
    return left_value + right_value;
}

// Rows 0 and 1 share 7 * z, and rows 1 and 2 share 9 * w, as value
// numbering leaves them.
[[runtime_only, noinline, link_name("slp_rows")]]
global void slp_rows(in f32 *rows, in f32 x, in f32 y, in f32 z, in f32 w) {
    rows[0] = 3.0f32 * x + 5.0f32 * y + 7.0f32 * z + 2.0f32 * w;
    rows[1] = 4.0f32 * x + 6.0f32 * y + 7.0f32 * z + 9.0f32 * w;
    rows[2] = 8.0f32 * x + 0.5f32 * y + 5.0f32 * z + 9.0f32 * w;
}

// The conversions separate the SLP trees. A dependence walk follows
// both inputs of each square through the shared computation.
[[runtime_only, noinline]]
global f32 slp_shared(in f32 a, in f32 b) {
#define SIX_SQUARES(x) x *= x; x *= x; x *= x; x *= x; x *= x; x *= x; x = (f32)(i32)x
    SIX_SQUARES(a);
    SIX_SQUARES(a);
    SIX_SQUARES(a);
    SIX_SQUARES(a);
#undef SIX_SQUARES
    return a * a + b * b;
}

global i32 slp_vectorization_entry() {
    f32 rows[3];
    slp_rows(&rows[0], 1.0f32, 2.0f32, 3.0f32, 4.0f32);
    return slp_shared(1.0f32, -2.0f32) == 5.0f32 &&
           slp_divisions(1.0, 5.0) == 0.8125 && rows[0] == 42.0f32 &&
           rows[1] == 73.0f32 && rows[2] == 60.0f32;
}
