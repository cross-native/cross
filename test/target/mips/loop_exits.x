// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Inclusive ranges with a common exit. The last iteration must never
// store beyond the endpoint, including for a single element.
[[noinline]]
global void stripe(volatile u32 *cursor, volatile u32 *limit, i32 direction) {
    if (!direction) return;
    if (direction > 0) {
        for (;;) {
#ifdef TEST_CACHE
            $::_cache(17, *cursor);
#else
            *cursor = 7;
#endif
            if (cursor == limit) break;
            cursor += 2;
        }
    } else {
        for (;;) {
#ifdef TEST_CACHE
            $::_cache(21, *cursor);
#else
            *cursor = 9;
#endif
            if (cursor == limit) break;
            cursor -= 2;
        }
    }
}

[[noinline]]
global void mark(u16 *first, u16 *stop, u16 tag) {
    if (first == stop || !tag) return;
    do {
        *first = (u16)(*first + tag);
        ++first;
    } while (first != stop);
}

[[noinline]]
global u32 north(u32 level, u32 bits) { return level + bits; }
[[noinline]]
global u32 south(u32 level, u32 bits) { return level - bits; }
[[noinline]]
global u32 east(u32 level, u32 bits) { return level ^ bits; }
[[noinline]]
global u32 west(u32 level, u32 bits) { return level | bits; }

[[noinline]]
global u32 route(u32 level, u32 bits) {
    if (bits & 8u32) {
        if (level >= 23u32 && !(bits & 1u32)) return north(level, bits);
        return south(level, bits);
    }
    if (level >= 23u32 && !(bits & 1u32)) return east(level, bits);
    return west(level, bits);
}

// The comparison also escapes as a value.
[[noinline]]
global u32 classify(u32 sample, u32 kind) {
    bool above = sample >= 23u32;
    if (kind == 1u32 && above) return 7u32;
    if (kind == 2u32 && above) return 9u32;
    return (u32)above;
}

[[noinline]]
global void shift_right(u8 *output, const u8 *input, u32 count) {
    const u8 *begin = input;
    input += count;
    output += count;
    do {
        *--output = *--input;
    } while (input != begin);
}

global u32 test_entry() {
    u32 row[9] = {};
    stripe(row + 1, row + 7, 1);
    stripe(row + 6, row + 2, -1);
    stripe(row, row, 0);
    stripe(row + 1, row + 1, -1);
    if (row[0] || row[8] || row[1] != 9) return 1;
    for (u32 i = 2; i < 8; ++i) {
        if (row[i] != (i & 1u32 ? 7u32 : 9u32)) return 2;
    }

    u16 tags[6] = {};
    mark(tags + 1, tags + 5, 41);
    mark(tags, tags, 1);
    mark(tags, tags + 6, 0);
    if (tags[0] || tags[5]) return 3;
    for (u32 i = 1; i < 5; ++i) if (tags[i] != 41) return 4;

    for (u32 level = 22; level <= 24; ++level) {
        for (u32 bits = 2; bits < 16; ++bits) {
            bool fast = level > 22u32 && (bits & 1u32) == 0;
            u32 expected = fast ? level ^ bits : level | bits;
            if (bits & 8u32) expected = fast ? level + bits : level - bits;
            if (route(level, bits) != expected) return 5;
        }
    }
    if (route(0x80000000u32, 10u32) != 0x8000000au32) return 6;

    u8 bytes[35];
    for (u32 i = 0; i < 35; ++i) bytes[i] = (u8)i;
    shift_right(bytes + 2, bytes + 1, 32);
    shift_right(bytes, bytes + 2, 1);
    if (bytes[0] != 1 || bytes[1] != 1 || bytes[34] != 34) return 7;
    for (u32 i = 2; i <= 33; ++i) if (bytes[i] != i - 1u32) return 8;
    if (classify(22, 1) || classify(23, 0) != 1 || classify(23, 1) != 7 ||
        classify(24, 2) != 9 || classify(0xffffffffu32, 3) != 1) return 9;
    return 0;
}

global u32 test_main() { return test_entry(); }
