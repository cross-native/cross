// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// A loop constant that leaves a loop whose call is rare. test_entry returns
// zero when every result matches the reference values, which were computed
// independently, and AArch64 calls it through test_main.

[[noinline]] global i32 rare(in i32 x) { return x * 3 + 1; }

// The -1 that each pass compares with leaves the loop although it calls.
global i32 cold_calls(in const i32 *keys, in u32 n) {
    i32 sum = 0;
    for (u32 i = 0u32; i < n; ++i) {
        i32 k = keys[i];
        if (k == -1) continue;
        if (k > 1000) sum += rare(k);
        else sum += k;
    }
    return sum;
}

global i32 keys[12] = {5, -1, 2000, 7, -1, 1500, 3, 999, 1001, -1, 0, 42};

global u32 test_entry() {
    if ($::runtime(cold_calls(keys, 12u32)) != 14562) return 1u32;
    if ($::runtime(cold_calls(keys, 5u32)) != 6013) return 2u32;
    if ($::runtime(cold_calls(keys, 0u32)) != 0) return 3u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
