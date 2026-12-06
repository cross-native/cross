// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each record is snapshotted before either end is stored. Overlap is
// allowed both within a record and with the following iteration.
[[noinline, runtime_only]]
global uptr reverse_records(in u8 *to, in const u8 *from, in uptr count, in uptr stop) {
    u8 *limit = to;
    to += count * 8;
    from += count * 8;
    uptr done = 0;
    while (to != limit) {
        if (done == stop) break;
        $::memmove(to - 8, from - 8, 8);
        to -= 8;
        from -= 8;
        ++done;
    }
    return done;
}

// The destination step feeds the latch directly. Both store halves
// must still address the preceding eight bytes after it moves.
[[noinline, runtime_only]]
global void reverse_all(in u8 *to, in const u8 *from, in u8 *limit) {
    if (to > limit) {
        do {
            $::memcpy(to, from, 8);
            from -= 8;
            to -= 8;
        } while (to > limit);
    }
}

global i32 test_entry() {
    u8 bytes[96];
    u8 want[96];
    u8 saved[8];
    for (uptr s = 0; s < 8; ++s) {
        for (uptr d = 0; d < 8; ++d) {
            for (uptr stop = 0; stop <= 4; ++stop) {
                for (uptr i = 0; i < 96; ++i) bytes[i] = want[i] = (u8)(1 + i * 29);
                uptr n = stop < 3 ? stop : 3;
                for (uptr k = 0; k < n; ++k) {
                    uptr pos = 24 - 8 * k;
                    for (uptr i = 0; i < 8; ++i) saved[i] = want[pos + s + i];
                    for (uptr i = 0; i < 8; ++i) want[pos + d + (stop == 4 ? 40 : 0) + i] = saved[i];
                }
                if (stop == 4) {
                    reverse_all(bytes + 64 + d, bytes + 24 + s, bytes + 40 + d);
                } else if (reverse_records(bytes + 8 + d, bytes + 8 + s, 3, stop) != n) {
                    return 1;
                }
                for (uptr i = 0; i < 96; ++i) if (bytes[i] != want[i]) return 2;
            }
        }
    }
    if (reverse_records(bytes, bytes, 0, 1) != 0) return 3;
    reverse_all(bytes, bytes, bytes);
    return 0;
}
