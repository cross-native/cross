// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// With few registers the middle loop keeps a copy of its counter in memory and
// borrows a register for it, under the copy's name. The counter itself must not
// lend its register to the inner loop then.
static i16 filled[32];
static i8 first[16];
static i8 kinds[16];
static const u32 table[25] = { 0 };
static volatile u32 seen;

[[noinline]] static u32 fill(i16 *to, const u32 *from, u32 count, u32 x) {
    for (u32 i = 0; i < count; i++) to[i] = 1;
    return x + 1;
}

[[noinline]] global u32 counters(u32 b) {
    for (u32 outer = 0; outer <= 15; outer += 3) {
        u64 middle = 1;
        while (middle) {
            b = fill(&filled[24], &table[18], 1, middle);
            for (i64 inner = 1; inner < 9; inner += 3) seen = (kinds[middle] ? first[0] : kinds[middle]);
            middle++;
        }
    }
    return b;
}
