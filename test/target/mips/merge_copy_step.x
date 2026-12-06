// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]]
global void copy_run(in u8 *destination, in const u8 *in_bytes, in uptr count) {
    u8 *whole_end = destination + (count & ~(uptr)7);
    u8 *end = destination + count;
#if defined(SPLIT_LATCH)
    while (destination != whole_end) {
        $::memcpy(destination, in_bytes, 8);
        destination += 8;
        in_bytes += 8;
    }
#else
    if (destination < whole_end) {
        do {
            $::memcpy(destination, in_bytes, 8);
            in_bytes += 8;
            destination += 8;
        } while (destination < whole_end);
    }
#endif
    while (destination != end) *destination++ = *in_bytes++;
}

[[noinline]]
global void shift_record(in u8 *to, in const u8 *from) {
    $::memmove(to, from, 8);
}

static u8 actual[96];
static u8 expected[96];

static void reset() {
    for (uptr i = 0; i < 96; ++i) {
        actual[i] = (u8)(i * 37 + 9);
        expected[i] = actual[i];
    }
}

static bool same() {
    for (uptr i = 0; i < 96; ++i) if (actual[i] != expected[i]) return 0;
    return 1;
}

global i32 test_entry() {
    for (uptr s = 0; s < 8; ++s) {
        for (uptr d = 0; d < 8; ++d) {
            for (uptr n = 0; n < 24; ++n) {
                reset();
                for (uptr i = 0; i < n; ++i) expected[40 + d + i] = expected[s + i];
                copy_run(&actual[40 + d], &actual[s], n);
                if (!same()) return 1;
            }
            reset();
            u8 snapshot[8];
            for (uptr i = 0; i < 8; ++i) snapshot[i] = expected[24 + s + i];
            for (uptr i = 0; i < 8; ++i) expected[24 + d + i] = snapshot[i];
            shift_record(&actual[24 + d], &actual[24 + s]);
            if (!same()) return 2;
        }
        for (uptr distance = 8; distance < 16; ++distance) {
            for (uptr n = 0; n < 24; ++n) {
                reset();
                for (uptr i = 0; i < n; ++i) expected[24 + s + i] = expected[24 + s + i - distance];
                copy_run(&actual[24 + s], &actual[24 + s - distance], n);
                if (!same()) return 3;
            }
        }
    }
    return 0;
}

global i32 test_main() { return test_entry(); }
