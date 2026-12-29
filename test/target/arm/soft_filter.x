// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 Cross contributors

// A comparison in the soft-float expansion crosses a debug marker
// for a copy which lowered to no instruction.
global f64 filter(const f64 *data, uptr count, uptr rounds) {
    f64 a = 0.125f64;
    f64 b = -0.25f64;
    for (uptr r = 0; r < rounds; ++r) {
        for (uptr i = 0; i < count; ++i) {
            f64 value = data[i] + a * 0.625f64 - b * 0.125f64;
            b = a;
            a = value;
        }
    }
    return a + b;
}
