// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Without dead code elimination the comparison with zero defines a register
// that nothing reads. A conversion that stages through the same register
// must stay behind it, not among the reads of an earlier value, which here
// is the step of the inner loop.
struct item { u8 head[4]; i8 flag; u8 mid[3]; i32 keys[5]; u8 more[5]; u16 tail[3]; };
static u64 gates[32] = { 0 };
static struct item items[7];
static const u32 limits[25] = { 0, 4, 0, 7, 1, 0, 2, 9, 0, 0, 3 };
static u32 steps;

[[noinline]] global u32 walk(u32 a, u32 b, u32 c) {
    f32 local[16] = { 0 };
    i64 rows = 11;
    for (i64 row = 0; row < rows; row++) {
        u32 n = (limits[row]);
        for (u32 i = 0; i < n; i++) {
            if ((i32)((gates[i + 1] < 0 ? 1 : (f64)1) + c) == items[6].keys[row & 3]) break;
            i16 unused = ((~0x80000000) + (items[6].mid[0] > 2 ? 1 : (-5)));
            steps++;
        }
    }
    return (a ^ b) ^ (i32)local[15];
}

[[noinline]] global void reset() { items[6] = items[0]; }

global u32 test_entry() {
    reset();
    if (walk(9, 5, 3) != 12) return 1;
    return steps != 4 + 7 + 1 + 2 + 9 + 3;
}
