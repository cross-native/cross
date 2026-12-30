// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 result;
global u32 amounts[32];
global u32 write_last(u32 n) {
    u32 x = 7;
    for (u32 i = 0; i < n; ++i) {
        x = (x << 3) + amounts[i];
        result = x;
    }
    return x;
}

global u32 scale(u32 n, u32 x) {
    u32 value = 7;
    for (u32 j = 0; j < n; ++j) {
        value ^= amounts[j];
        value += x * 17;
    }
    return value;
}
