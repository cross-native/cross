// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The loop over `i` never runs, so `total` keeps its first value on both
// paths to the last loop. MIPS forms it in the register that one path copies
// it from, and the other path has no copy that names it.
struct Pair { u16 low; i64 high; };
static i8 steps[33];
static i16 words[12] = { 0 };
static struct Pair pairs[3][2];
static const i32 masks[16] = { 0 };

[[noinline]] global u32 keep_total(u32 enter) {
    u32 local[24] = { 0 };
    i64 total = -7;
    if (enter) {
        for (i32 low = 0, high = 11; low < high; low++, high--) {
            u32 word = local[0];
            local[0] = local[high];
            local[high] = word;
        }
        u64 end = 1;
        for (u64 i = 2; i < end; ++i) {
            for (u8 j = 24; j-- > 0;) words[i + 1] &= 1;
            total &= masks[i - 2];
        }
        pairs[2][1].low -= steps[24];
    }
    for (u32 i = 0; i < 2; i += 2) {
        for (u32 j = 1; j < 5; j++) enter += local[j];
        total += 1;
    }
    return (u32)total ^ local[21];
}

global i32 test_entry() {
    if (keep_total(1) != 0xfffffffa) return 1;
    if (keep_total(0) != 0xfffffffa) return 2;
    return 0;
}

global i32 test_main() { return test_entry(); }
