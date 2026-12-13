// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 table[16];

global i64 address;
global void widen() { address = (i64)(i32)(uptr)table; }

global u32 bucket(i64 index, u32 mode) {
    i32 width = mode == 4 ? 5 : mode == 9 ? 11 : 13;
    if (mode & 1) return table[(u64)index % width];
    return table[index - (index / width) * width];
}

global i64 large(u64 dividend, u64 divisor) {
    return (i64)(i32)(dividend % divisor);
}

struct duo { f32 high; f32 low; };
global f32 blend(struct duo pair) { return pair.low + pair.high; }
