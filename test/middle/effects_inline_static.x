// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[always_inline, effects(reads(inaccessible), writes(inaccessible))]]
static u32 counter(bool bump) {
    static u32 count;
    if (bump) count += 1;
    return count;
}

[[noinline, effects(reads(inaccessible))]]
global u32 peek() { return counter((bool)0); }

global u32 test_entry() {
    u32 a = peek();
    counter((bool)1);
    u32 b = peek();
    if (b - a != 1) return 1;

    // The intervening peek must observe the first of two updates.
    counter((bool)1);
    u32 c = peek();
    counter((bool)1);
    if (c - b != 1 || peek() - c != 1) return 2;
    return 0;
}

global u32 test_main() { return test_entry(); }
