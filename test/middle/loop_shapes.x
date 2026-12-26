// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loops that step their counter in or before the test, and loops that
// return to their test from several places.
[[noinline]] global u32 *copy(u32 *to, in const u32 *from, u32 n) {
    while (n-- != 0u32) *to++ = *from++;
    return to;
}

[[noinline]] global i32 sum(in const i32 *from, i32 n) {
    i32 total = 0;
    while (n-- > 0) total += *from++;
    return total;
}

// The code after the loop reads the step that the failed test took.
[[noinline]] global i32 count_after(in const i32 *from, i32 n) {
    i32 total = 0;
    while (n-- > 0) total += from[n];
    return total * 100 + n;
}

[[noinline]] global i32 find_last(in const i32 *from, i32 n, i32 key) {
    while (n-- > 0) if (from[n] == key) break;
    return n;
}

// A signed counter that stays live leaves by an equality test.
[[noinline]] global i32 last_index(in const i32 *from, i32 n) {
    i32 found = -1;
    for (i32 i = 0; i < n; ++i) found = (found & from[i]) + i;
    return found;
}

[[noinline]] global void cap(u32 *p, u32 n, u32 limit) {
    for (u32 i = n; i-- > 0u32;) if (p[i] > limit) p[i] = limit;
}

[[noinline]] global u32 skip_odd(in const u32 *p, u32 n) {
    u32 total = 0u32;
    u32 i = 0u32;
    while (i < n) {
        const u32 value = p[i];
        ++i;
        if ((value & 1u32) != 0u32) continue;
        if (value > 100u32) {
            total += 1000u32;
            continue;
        }
        total += value * i;
    }
    return total + i;
}

// Two latches carry different steps.
[[noinline]] global u32 hop(in const u8 *p, u32 n) {
    u32 total = 0u32;
    u32 i = 0u32;
    while (i < n) {
        total = total * 3u32 + p[i];
        if (p[i] == 2u8) {
            i += 2u32;
            continue;
        }
        ++i;
    }
    return total * 16u32 + i;
}

// Both loops start at one test.
[[noinline]] global u32 together(u32 rows, in const u8 *widths) {
    u32 total = 0u32;
    u32 width = 0u32;
    for (;;) {
        while (width != 0u32) {
            total += width * rows;
            --width;
        }
        if (rows == 0u32) break;
        --rows;
        width = widths[rows];
    }
    return total;
}

[[noinline]] global u32 retry(u32 seed, u32 tries) {
    u32 state = seed;
again:
    if (tries-- == 0u32) return state;
    state = state * 5u32 + 1u32;
    if ((state & 1u32) != 0u32) goto again;
    state ^= tries;
    if ((state & 4u32) != 0u32) goto again;
    return state + 1000u32;
}

[[noinline]] global u32 narrow(in const u8 *p, u8 n) {
    u32 total = 0u32;
    while (n-- != 0u8) total = total * 2u32 + p[n];
    return total * 256u32 + n;
}

[[noinline]] global u64 wide(in const u32 *p, u64 n) {
    u64 total = 0u64;
    while (n-- != 0u64) total = total * 7u64 + p[(uptr)n];
    return total + n;
}

// A fixed bound can disappear when only the test needs the counter.
[[noinline]] global u32 fixed_sum(in const u32 *p) {
    u32 total = 0;
    for (i32 i = -3; i < 5; ++i) total += *p++;
    return total;
}

// A branch on the sign alone needs no register for the bound.
[[noinline]] global u32 downward(in const u32 *p) {
    u32 total = 0;
    for (i32 i = 7; i > -1; --i) total += *p++ ^ (u32)i;
    return total;
}

[[noinline]] global u32 upward(in const u32 *p) {
    u32 total = 0;
    for (i32 i = -7; i < 1; ++i) total += *p++ ^ (u32)-i;
    return total;
}

[[noinline]] global u32 fixed_scan(in const u32 *p) {
    u32 total = 0;
    for (i32 i = 0; i < 8; ++i) {
        u32 x = *p++;
        if (x > 255) return total + (u32)i;
        if (x & 1) continue;
        total += x;
    }
    return total;
}

[[noinline]] global u32 stepped(in const u32 *p, i32 start) {
    u32 total = 0;
    for (i32 i = start; i < 7; i += 2) total += *p++;
    return total;
}

global u32 test_entry() {
    u32 values[8] = {4u32, 7u32, 300u32, 10u32, 1u32, 2u32, 200u32, 6u32};
    u32 copied[8] = {};
    if (fixed_sum(values) != 530 || fixed_scan(values) != 6) return 15;
    if (downward(values) != 524 || upward(values) != 524) return 18;
    if (stepped(values, 0) != 321 || stepped(values, 8) != 0) return 16;
    if (copy(copied, values, 8u32) != copied + 8 || copied[0] != 4u32 || copied[7] != 6u32) return 1;
    if (copy(copied, values + 1, 0u32) != copied || copied[0] != 4u32) return 2;
    i32 signs[5] = {3, -4, 5, -6, 7};
    if (sum(signs, 5) != 5 || sum(signs, 0) != 0 || sum(signs, -3) != 0) return 3;
    if (count_after(signs, 5) != 499 || count_after(signs, 0) != -1 || count_after(signs, -3) != -4) return 4;
    if (find_last(signs, 5, 5) != 2 || find_last(signs, 5, 9) != -1 || find_last(signs, 0, 3) != -1) return 5;
    if (last_index(signs, 5) != 9 || last_index(signs, 0) != -1 || last_index(signs, -2) != -1) return 14;
    if (skip_odd(values, 8u32) != 4u32 + 1000u32 + 40u32 + 12u32 + 1000u32 + 48u32 + 8u32 ||
        skip_odd(values, 0u32) != 0u32) return 6;
    cap(copied, 8u32, 9u32);
    for (u32 i = 0u32; i < 8u32; ++i) if (copied[i] != (values[i] > 9u32 ? 9u32 : values[i])) return 7;
    if (fixed_scan(copied) != 12) return 17;
    cap(copied, 0u32, 0u32);
    if (copied[0] != 4u32) return 8;
    const u8 bytes[6] = {1u8, 2u8, 9u8, 3u8, 2u8, 5u8};
    if (hop(bytes, 6u32) != ((1u32 * 3u32 + 2u32) * 3u32 + 3u32) * 3u32 * 16u32 + 2u32 * 16u32 + 6u32) return 9;
    if (together(3u32, bytes) != 93u32 || together(0u32, bytes) != 0u32) return 10;
    if (retry(3u32, 0u32) != 3u32 || retry(3u32, 1u32) != 1016u32 || retry(2u32, 9u32) != 1314u32) return 11;
    if (narrow(bytes, 6u8) != 257u32 * 256u32 + 255u32 || narrow(bytes, 0u8) != 255u32) return 12;
    if (wide(values, 3u64) != 14752u64 || wide(values, 0u64) != 0u64 - 1u64) return 13;
    return 0;
}
global u32 test_main() { return test_entry(); }
