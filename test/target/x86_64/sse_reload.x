// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 weighted(in const f32 *p) {
    f32 a = p[0], b = p[1], c = p[2], d = p[3];
    f32 e = p[4], f = p[5], g = p[6], h = p[7];
    return (a * b - c * d) * (e * f - g * h) -
           (a - h) * (b - g) + (c - f) * (d - e);
}

global i32 test_entry() {
    f32 p[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    return weighted(p) != 228;
}
