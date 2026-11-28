// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Each record starts with its payload length and ends with a marker.
[[noinline]] global u32 marked_offset(in const u8 *bytes, in u32 target) {
    const u8 *start = bytes;
    u32 found = 0;
    if (target != 0) {
        for (;;) {
            const u8 length = *bytes++;
            bytes += length;
            if (*bytes++ == 7u8 && ++found == target) break;
        }
    }
    return (u32)(bytes - start);
}

global u32 test_entry() {
    const u8 bytes[11] = {2, 7, 42, 7, 0, 1, 1, 9, 7, 0, 7};
    if (marked_offset(bytes, 0u32) != 0u32) return 1u32;
    if (marked_offset(bytes, 1u32) != 4u32) return 2u32;
    if (marked_offset(bytes, 2u32) != 9u32) return 3u32;
    if (marked_offset(bytes, 3u32) != 11u32) return 4u32;
    return 0u32;
}

global u32 test_main() { return test_entry(); }
