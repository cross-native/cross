// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Both latch arms produce the next loop condition. The even arm
// can branch straight back to the load on the comparison flags.
[[noinline, runtime_only]]
global u32 accumulate(const u32 *items, u32 low, u32 high, u32 start) {
    u32 total = 0;
    bool again = start != 0;
    while (again) {
        u32 item = *items++;
        total = total * 3 + item;
        if (item & 1u32) again = item < low;
        else again = item > high;
    }
    return (total ^ low) + 7;
}
