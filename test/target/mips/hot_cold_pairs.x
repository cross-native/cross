// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Code that hot_cold_pairs.prof shows never ran reads tables through high
// parts that run on hot paths. sum_rare's loop reads `table` only on its
// rare arm, so the `lui` of the table's address leaves the loop for its
// preheader while every load that adds the low part is in that arm;
// rejoin's rare arm continues into hot code that starts by forming a high
// part. `table` lies 36 KiB into its section, so a high part relocated
// without its low part carries wrong where the section's address has its
// low half at 0x8000 or above. test_entry (test_main for AArch64) returns
// zero when every result matches values computed independently.

static u32 filler[9216];
static u32 table[8];
static u32 other[8];

[[noinline, runtime_only]]
global u32 *filler_at(in u32 i) {
    return &filler[i % 9216u32];
}

[[noinline, runtime_only]]
global u32 sum_rare(in const u32 *v, in u32 n) {
    u32 s = 0u32;
    for (u32 i = 0u32; i < n; ++i) {
        const u32 x = v[i];
        if (x == 1000u32) {
            s += table[i & 7u32] + table[(i + 3u32) & 7u32];
        } else {
            s += x;
        }
    }
    return s;
}

[[noinline, runtime_only]]
global u32 rejoin(in u32 x) {
    u32 y = x;
    if (x == 77u32) {
        y = other[6u32] * x + 5u32;
    }
    return other[5u32] + y;
}

global i32 test_entry() {
    for (u32 i = 0u32; i < 8u32; ++i) {
        table[i] = i * 37u32 + 1u32;
        other[i] = i * 11u32 + 2u32;
    }
    u32 v[12];
    for (u32 i = 0u32; i < 12u32; ++i) v[i] = i == 5u32 ? 1000u32 : i + 1u32;
    *filler_at(9215u32) = 5u32;
    if (*filler_at(9215u32) != 5u32) return 1;
    if (sum_rare(&v[0], 12u32) != 0x00000103u32) return 2;
    if (rejoin(77u32) != 0x000014b2u32 || rejoin(4u32) != 0x0000003du32) return 3;
    return 0;
}

global i32 test_main() { return test_entry(); }
