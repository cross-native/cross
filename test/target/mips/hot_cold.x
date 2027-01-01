// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Rare paths that hot_cold.prof shows never ran, so that
// -freorder-blocks-and-partition moves them to cold parts: one that
// returns, one that calls and goes back, one that loops, one that calls and
// returns through the frame, one that a likely branch reaches without the
// profile, cases of a jump table, and a whole loop. test_entry (test_main
// for AArch64) runs every path and returns zero when each result matches a
// value computed independently.

global u32 note_calls = 0u32;
global u32 seen = 0u32;

// Another definition may replace a weak one, so calls of note change every
// register that the ABI does not preserve.
[[noinline, runtime_only, weak]]
global u32 note(in u32 value) {
    note_calls += 1u32;
    return value * 3u32 + 1u32;
}

[[noinline, runtime_only]]
global u32 cold_returns(in u32 x, in u32 y) {
    if (x == 7u32) {
        return y * 5u32 + x;
    }
    return x + y;
}

[[noinline, runtime_only]]
global u32 cold_calls(in u32 x) {
    u32 total = x;
    if (x > 1000u32) {
        total = note(x) + note(x + 1u32);
    }
    return total + 1u32;
}

[[noinline, runtime_only]]
global u32 cold_loops(in u32 x, in u32 n) {
    u32 total = x;
    if (n > 8u32) {
        for (u32 i = 0u32; i < n; ++i) total = total * 3u32 + i;
    }
    return total;
}

[[noinline, runtime_only]]
global u32 cold_frame(in u32 x, in u32 y) {
    if (x == 3u32) {
        const u32 a = note(y);
        return note(a + x) ^ y;
    }
    if (y == 0u32) return note(x);
    return x * y;
}

[[noinline, runtime_only]]
global u32 cold_likely(in u32 x, in u32 y) {
    u32 r;
    if (x < 1000u32) {
        r = x * 3u32 + y;
    } else {
        r = (y ^ x) * 5u32 + (x >> 3);
        seen = r;
    }
    return r + 1u32;
}

[[noinline, runtime_only]]
global u32 cold_table(in u32 k, in u32 v) {
    u32 r = v;
    switch (k) {
    case 0: r = v + 11u32; break;
    case 1: r = v * 7u32; break;
    case 2: r = v ^ 0x55u32; break;
    case 3: r = (v << 2) + 9u32; seen = r; break;
    case 4: r = v - 9u32; break;
    case 5: r = v << 3; break;
    case 6: r = v * v; break;
    case 7: r = ~v; seen = v; break;
    case 8: r = v >> 1; break;
    case 9: r = v | 0x100u32; break;
    default: r = 0u32; break;
    }
    return r + k;
}

// The entry goes straight into the cold loop, whose sum and counter both
// start with the same zero.
[[noinline, runtime_only]]
global u32 cold_entry(in u32 n, in u32 x) {
    u32 total = 0u32;
    for (u32 i = 0u32; i < n; ++i) total = total * 3u32 + note(x + i);
    return total;
}

// The load is safe only on the common path.
[[noinline, runtime_only]]
global u32 cold_head(in const u32 *p, in u32 y) {
    if (!p) {
        seen = y * 7u32;
        return y ^ 51u32;
    }
    return *p + y;
}

global i32 test_entry() {
    u32 total = 0u32;
    for (u32 i = 0u32; i < 12u32; ++i) {
        total = total * 31u32 + cold_returns(i, 3u32);
        total = total * 31u32 + cold_calls(i * 100u32);
        total = total * 31u32 + cold_loops(i, i);
        total = total * 31u32 + cold_frame(i, i & 1u32);
        total = total * 31u32 + cold_likely(i * 200u32, i);
        total = total * 31u32 + cold_table(i, i + 5u32);
    }
    if (total != 0xa819e238u32 || note_calls != 10u32 || seen != 0x2bf2u32) return 1;
    if (cold_entry(3u32, 5u32) != 223u32 || cold_entry(0u32, 5u32) != 0u32) return 2;
    if (cold_head(&seen, 4u32) != 0x2bf6u32) return 3;
    if (cold_head((const u32 *)0, 4u32) != 55u32 || seen != 28u32) return 4;
    return 0;
}

global i32 test_main() { return test_entry(); }
