// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global void record_notice(i32 *cell, i32 code) { *cell = code * 3 + 1; }
global i32 scale_code(i32 code) { return code * 7 + 3; }
global i32 sum_codes(i32 a, i32 b, i32 c, i32 d, i32 e,
                     i32 f, i32 g, i32 h, i32 i, i32 j) {
    return a + b + c + d + e + f + g + h + i + j;
}
