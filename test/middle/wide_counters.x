// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global i32 data[64];

// One address is formed from the counter in each pass.
[[noinline, runtime_only]] global u32 plain(const i32 *a, i32 from, i32 to) {
    u32 sum = 0;
    for (i32 i = from; i < to; ++i) sum = (sum << 1) ^ (u32)a[i];
    return sum;
}

[[noinline, runtime_only]] global u32 shifted(const i32 *a, i32 from, i32 to, i32 skip) {
    u32 sum = 0;
    for (i32 i = from; i < to; ++i) sum = (sum << 1) ^ (u32)a[i + skip];
    return sum;
}

[[noinline, runtime_only]] global u32 strided(const i32 *a, i32 from, i32 to, i32 step) {
    u32 sum = 0;
    for (i32 i = from; i < to; i += step) sum = (sum << 1) ^ (u32)a[i];
    return sum;
}

[[noinline, runtime_only]] global u32 backward(const i32 *a, i32 from, i32 to) {
    u32 sum = 0;
    for (i32 i = from; i > to; --i) sum = (sum << 1) ^ (u32)a[i];
    return sum;
}

// The loop reads the counter itself as well.
[[noinline, runtime_only]] global u32 numbered(const i32 *a, i32 from, i32 to) {
    u32 sum = 0;
    for (i32 i = from; i < to; ++i) sum = (sum << 1) ^ (u32)(a[i] + i);
    return sum;
}

// The counter's last value survives the loop.
[[noinline, runtime_only]] global i32 last(i32 *a, i32 from, i32 to, i32 step) {
    i32 i = from;
    for (; i < to; i += step) a[i] ^= 0x55;
    return i;
}

// The loop can stop at a value.
[[noinline, runtime_only]] global i32 find(const i32 *a, i32 from, i32 to, i32 wanted) {
    for (i32 i = from; i < to; ++i)
        if (a[i] == wanted) return i;
    return -1;
}

// The counter reaches the ends of its type.
[[noinline, runtime_only]] global u32 far(const i32 *a, i32 from, i32 to) {
    u32 sum = 0;
    for (i32 i = from; i < to; ++i) sum = (sum << 1) ^ (u32)a[i - from];
    return sum;
}

static i32 value(i32 i) { return i * 0x01010107 ^ i >> 1; }

global i32 test_main() {
    for (i32 i = 0; i < 64; i++) data[i] = value(i - 32);
    const i32 *middle = data + 32;
    for (i32 from = -32; from < 34; from += 11)
        for (i32 to = -32; to <= 32; to += 8) {
            u32 forward = 0, thirds = 0, reverse = 0, counted = 0;
            for (i32 i = from; i < to; ++i) {
                forward = (forward << 1) ^ (u32)value(i);
                counted = (counted << 1) ^ (u32)(value(i) + i);
                if ((i - from) % 3 == 0) thirds = (thirds << 1) ^ (u32)value(i);
            }
            for (i32 i = to - 1; i >= from; --i) reverse = (reverse << 1) ^ (u32)value(i);
            if (plain(middle, from, to) != forward) return 1;
            if (shifted(middle - 5, from, to, 5) != forward || shifted(middle + 7, from, to, -7) != forward) return 2;
            if (strided(middle, from, to, 3) != thirds) return 3;
            if (backward(middle, to - 1, from - 1) != reverse) return 4;
            if (numbered(middle, from, to) != counted) return 5;
            const i32 end = last(data + 32, from, to, 3);
            if (end != (from < to ? from + (to - from + 2) / 3 * 3 : from)) return 6;
            for (i32 i = from; i < to; ++i) {
                if (data[i + 32] != ((i - from) % 3 ? value(i) : value(i) ^ 0x55)) return 7;
                data[i + 32] = value(i);
            }
            if (find(middle, from, to, value(9)) != (from <= 9 && 9 < to ? 9 : -1)) return 8;
        }
    u32 sum = 0;
    for (i32 i = 0; i < 7; ++i) sum = (sum << 1) ^ (u32)value(i);
    if (far(middle, 2147483640, 2147483647) != sum || far(middle, -2147483647 - 1, -2147483641) != sum) return 9;
    return 0;
}

global i32 test_entry() { return test_main(); }
