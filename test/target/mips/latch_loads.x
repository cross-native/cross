// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// At a speed goal a loop's latch joins a body that waits for a load, so
// that the latch's increments run during the wait: `widen` and `accumulate`
// read no loaded value in the instruction after its load. test_entry
// returns zero when every result matches.

[[noinline]] global void widen(in i32 *to, in const i16 *from, in i32 count) {
    for (i32 i = 0; i < count; i++) to[i] = (i32)from[i] << 16;
}

[[noinline]] global void accumulate(in i32 *to, in const i32 *delta, in i32 count) {
    for (i32 i = 0; i < count; i++) to[i] += delta[i];
}

global i16 halves[5] = { 1, -1, 32767, -32768, 7 };
global i32 sums[5];
global i32 deltas[5] = { 10, -20, 30, -40, 50 };

global u32 test_entry() {
    widen(sums, halves, 5);
    if (sums[0] != 65536 || sums[1] != -65536 || sums[2] != 0x7fff0000 ||
        sums[3] != (i32)0x80000000u32 || sums[4] != 0x70000) return 1u32;
    accumulate(sums, deltas, 5);
    if (sums[0] != 65546 || sums[1] != -65556 || sums[4] != 0x70032) return 2u32;
    accumulate(sums, deltas, 0);
    if (sums[2] != 0x7fff001e) return 3u32;
    return 0u32;
}
