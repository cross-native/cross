// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline, runtime_only]]
global u32 trailing(in const u8 *bytes, in u32 start, in u32 stop) {
    if (start >= stop) return 0u32;
    u32 count = 4u32;
    while (count != 0u32 && bytes[start + count - 1u32] == 2u8) --count;
    return count * 256u32 + bytes[start + 3u32];
}

[[noinline, runtime_only]]
global u32 overwrite(in u8 *bytes, in u8 *destination, in const u8 *starts,
                     in u32 windows, in u32 width) {
    if (width == 0u32) return 0u32;
    u32 sum = 0u32;
    for (u32 k = 0u32; k < windows; ++k) {
        u32 start = starts[k];
        u32 count = width;
        while (count != 0u32 && bytes[start + count - 1u32] == 2u8) --count;
        u32 before = bytes[start + width - 1u32];
        *destination = 7u8;
        sum += count * 256u32 + before * 8u32 + bytes[start + width - 1u32];
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 step(in u8 *bytes, in u8 *write, in u32 limit) {
    u32 i = 0u32;
    while (i < limit && bytes[i] != 0u8) {
        *write = 0u8;
        ++i;
    }
    return i;
}

[[noinline, runtime_only]]
global u32 changed(in u8 *bytes, in u8 *destination, in u32 start) {
    u32 count = 4u32;
    while (count != 0u32 && bytes[start + count - 1u32] == 2u8) {
        *destination = 1u8;
        --count;
    }
    return count * 256u32 + bytes[start + 3u32];
}

[[noinline, runtime_only]]
global u32 until_zero(in const u8 *bytes, in u32 enabled) {
    if (!enabled) return 0u32;
    const u8 *p = bytes;
    while (*p != 0u8) ++p;
    return (u32)(p - bytes) * 256u32 + bytes[0];
}

[[noinline, runtime_only]]
global u32 observed(in volatile u8 *bytes, in u32 limit) {
    u32 i = 0u32;
    while (i < limit && bytes[i] != 0u8) ++i;
    if (limit == 0u32) return 0u32;
    return i * 16u32 + bytes[0];
}

// Both the first comparison and the exit index use the last byte of a
// window. A runtime width keeps the backward scan eligible for entry
// copying when complete peeling is enabled.
[[noinline, runtime_only]]
global u32 scan_windows(in const u8 *bytes, in const u8 *starts,
                        in u32 windows, in u32 width) {
    if (width == 0u32) return 0u32;
    u32 sum = 0u32;
    for (u32 k = 0u32; k < windows; ++k) {
        u32 i = starts[k];
        u32 left = width;
        while (left != 0u32 && bytes[i + left - 1u32] == 2u8) --left;
        sum += left * 8u32 + bytes[i + width - 1u32];
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 end_byte(in const u8 *bytes, in const u32 *starts, in u32 n) {
    u32 sum = 0u32;
    for (u32 w = 0u32; w < n; ++w) {
        u32 start = starts[w];
        u32 left = 4u32;
        while (left != 0u32 && bytes[start + left - 1u32] == 2u8) --left;
        sum += left * 8u32 + bytes[start + 3u32];
    }
    return sum;
}

[[noinline, runtime_only]]
global u32 written_end(in u8 *bytes, in u8 *write, in volatile u8 *observed,
                       in const u32 *starts, in u32 n) {
    u32 sum = 0u32;
    for (u32 w = 0u32; w < n; ++w) {
        u32 start = starts[w];
        u32 left = 4u32;
        while (left != 0u32 && bytes[start + left - 1u32] == 2u8) {
            *write = (u8)left;
            --left;
        }
        sum += left * 8u32 + bytes[start + 3u32] + observed[start + 3u32];
    }
    return sum;
}

global i32 test_entry() {
    u8 b[6] = {5u8, 2u8, 2u8, 2u8, 2u8, 3u8};
    if (trailing(0, 2u32, 2u32) != 0u32) return 1;
    if (trailing(b, 1u32, 3u32) != 2u32) return 2;
    if (trailing(b, 0u32, 3u32) != 258u32) return 3;
    if (trailing(b, 2u32, 3u32) != 1027u32) return 4;
    u8 start[1] = {1u8};
    if (overwrite(b, &b[5], start, 1u32, 4u32) != 18u32 || b[5] != 7u8) return 5;
    if (overwrite(b, &b[4], start, 1u32, 4u32) != 23u32 || b[4] != 7u8) return 6;
    if (step(0, 0, 0u32) != 0u32 || observed(0, 0u32) != 0u32) return 7;
    if (step(b, &b[2], 6u32) != 2u32 || b[2] != 0u8) return 8;
    if (observed(b, 6u32) != 37u32) return 9;
    u8 c[4] = {2u8, 2u8, 2u8, 2u8};
    if (changed(c, &c[3], 0u32) != 1u32) return 10;
    c[3] = 2u8;
    if (changed(c, &c[2], 0u32) != 770u32) return 11;
    if (scan_windows(0, 0, 0u32, 4u32) != 0u32) return 12;
    u8 windows[6] = {2u8, 3u8, 2u8, 2u8, 2u8, 7u8};
    u8 starts[3] = {1u8, 2u8, 0u8};
    if (scan_windows(windows, starts, 3u32, 4u32) != 67u32) return 13;
    u8 walk[3] = {9u8, 4u8, 0u8};
    if (until_zero(0, 0u32) != 0u32 || until_zero(&walk[2], 1u32) != 0u32) return 14;
    if (until_zero(walk, 1u32) != 521u32) return 15;
    if (scan_windows(0, 0, 1u32, 0u32) != 0u32 || overwrite(0, 0, 0, 1u32, 0u32) != 0u32)
        return 16;
    if (scan_windows(windows, starts, 3u32, 1u32) != 15u32) return 17;
    u8 window[4] = {2u8, 2u8, 2u8, 2u8};
    u32 origin[1] = {0u32};
    if (end_byte(0, 0, 0u32) != 0u32 || end_byte(window, origin, 1u32) != 2u32)
        return 18;
    for (u32 i = 0u32; i < 4u32; ++i) {
        window[3u32 - i] = 5u8;
        u32 expected = (4u32 - i) * 8u32 + (i == 0u32 ? 5u32 : 2u32);
        if (end_byte(window, origin, 1u32) != expected) return 19;
        window[3u32 - i] = 2u8;
    }
    // The index wraps at 32 bits before conversion to pointer width.
    origin[0] = 0xfffffffdu32;
    window[0] = 5u8;
    if (end_byte(window, origin, 1u32) != 37u32) return 20;
    origin[0] = 0u32;
    window[0] = 2u8;
    if (written_end(window, &window[3], window, origin, 1u32) != 2u32) return 21;
    window[3] = 2u8;
    if (written_end(window, &window[2], window, origin, 1u32) != 28u32) return 22;
    return 0;
}
global i32 test_main() { return test_entry(); }
