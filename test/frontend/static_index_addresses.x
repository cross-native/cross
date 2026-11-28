// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

struct Bank { u16 bins[7]; };
struct Links { const u16 *first; uptr last; };
global struct Bank storage;
global u16 tally[8];
global struct Links links[] = {
    { &tally[5 - 5], (uptr)&tally[28 >> 2] },
    { &storage.bins[1 + 2], (uptr)&storage.bins[sizeof(u16)] },
};
global u16 *positions[] = { &tally[(9 % 4) + 2], &tally[3 * 2] };

global i32 test_entry() {
    return links[0].first != &tally[0] || links[0].last != (uptr)&tally[7] ||
           links[1].first != &storage.bins[3] || links[1].last != (uptr)&storage.bins[2] ||
           positions[0] != &tally[3] || positions[1] != &tally[6];
}

global i32 test_main() { return test_entry(); }
