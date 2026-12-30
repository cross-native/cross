// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Tests of single bits of a value whose high bits are the same on every way
// to them. test_entry returns zero when every result is right.

[[noinline, runtime_only]]
global u32 step(u32 *count, u32 x) { *count += x; return *count; }

// The mode is 21 or 22: bit 4 is set and bit 3 is not.
[[noinline, runtime_only]]
global u32 masked(u32 x, u32 *count, const u32 *p) {
    u32 mode = 21u32;
    if (x > 9u32) { mode = 22u32; x = step(count, x); }
    if ((mode & 16u32) == 0u32) x += p[1];
    if ((mode & 8u32) != 0u32) x += p[2];
    if (((mode ^ 24u32) & 8u32) == 0u32) x += p[3];
    if (((mode | 32u32) & 48u32) != 48u32) x += p[4];
    return x + mode;
}

// Every way to the second test knows its outcome.
[[noinline, runtime_only]]
global u32 routed(u32 kind, u32 *count) {
    u32 flags;
    if (kind == 3u32) { flags = 6u32; step(count, 1u32); }
    else if (kind == 5u32) { flags = 9u32; step(count, 2u32); }
    else { flags = 12u32; step(count, 3u32); }
    if ((flags & 5u32) == 1u32) return step(count, 100u32);
    return step(count, 200u32);
}

global i32 test_entry() {
    const u32 p[5] = {1000u32, 2000u32, 3000u32, 4000u32, 5000u32};
    u32 count = 7u32;
    if (masked(4u32, &count, p) != 25u32 || count != 7u32) return 1;
    if (masked(10u32, &count, p) != 39u32 || count != 17u32) return 2;
    if (routed(3u32, &count) != 218u32) return 3;
    if (routed(5u32, &count) != 320u32) return 4;
    if (routed(7u32, &count) != 523u32) return 5;
    return 0;
}

global i32 test_main() { return test_entry(); }
