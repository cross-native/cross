// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] static u32 relay();

[[noinline, effects(reads(inaccessible), writes(inaccessible))]]
global u32 descend(u32 depth) {
    static u32 visits;
    u32 before = visits;
    if (!depth) {
        visits = before + 1;
        return 0;
    }
    // The final step goes through a caller with inferred effects.
    if (depth == 1) {
        relay();
        return visits - before;
    }
    u32 child = descend(depth - 1);
    return child + (visits - before);
}

[[noinline]] static u32 relay() { return descend(0); }

global u32 test_entry() {
    if (descend(4) != 4) return 1;
    if (descend(1) != 1) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
