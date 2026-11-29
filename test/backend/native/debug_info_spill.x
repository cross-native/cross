// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 product(in u32 first, in u32 second) {
    return first * second + 3u32;
}

global volatile u32 seen, left = 13u32, right = 27u32;
global u32 entry(in u32 choice) {
    u32 picked;
    if (choice) {
        picked = left;
        seen = choice + 1u32;
    } else {
        picked = right;
        seen = 87u32;
    }
    seen = picked;
    return picked + 2u32;
}
