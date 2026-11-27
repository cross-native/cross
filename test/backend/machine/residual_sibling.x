// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global i64 residual_sibling_target(in i64 a, in i64 b, in i64 c, in i64 d,
                                  in i64 e, in i64 f, in i64 g, in i64 h) {
    return a + 2 * b + 3 * c + 5 * d + 7 * e + 11 * f + 13 * g + 17 * h;
}

[[noinline]]
global i64 residual_sibling_entry(in i64 a, in i64 b, in i64 c, in i64 d,
                                 in i64 e, in i64 f, in i64 g, in i64 h) {
    return residual_sibling_target(h, c, e, b, g, d, a, f);
}
