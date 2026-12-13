// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 trace;

[[noinline]] global u32 consume(u32 word) {
    trace = word;
    return word + 1;
}

[[noinline]] global u32 bridge(u32 word) {
    return consume(word) + 3;
}

[[noinline]] global u64 retain_value(u64 seed, u32 word) {
    u32 left = bridge(word);
    u32 right = bridge(word + 1);
    return seed * seed ^ (u64)(left + right);
}

[[noinline]] global i32 choose(i32 word, i32 fallback) {
    $::_sync();
    if (word < 0) return word;
    return fallback;
}

[[noinline]] global i64 expand(i32 word, i32 other) {
    return (i64)choose(word, other) + 2i64;
}

[[noinline]] global i64 convert(u64 wide, i32 other) {
    return (i64)choose((i32)wide, other) - 3i64;
}

// A short input goes straight to the tail. Each long path has its own
// header and stride, then rejoins the original parameter values.
[[noinline]] global u32 sample(const u32 *keys, const u32 *values, u32 count, u32 dense) {
    if (count >= 12u32) {
        if (dense) {
            if (*keys == 0) {
                ++keys;
                ++values;
                --count;
            }
            u32 span = count & ~7u32;
            count -= span;
            const u32 *limit = keys + span;
            do {
                u32 prior = *keys, next = *values;
                keys += 2;
                values += 2;
                if (prior < next) return 1;
            } while (keys != limit);
        } else {
            if (*values == 0) {
                keys += 2;
                values += 2;
                count -= 2;
            }
            u32 span = count & ~3u32;
            count -= span;
            const u32 *limit = keys + span;
            do {
                u32 prior = *keys, next = *values;
                keys += 4;
                values += 4;
                if (prior < next) return 2;
            } while (keys != limit);
        }
    }
    if (count != 0u32) {
        const u32 *stop = keys + count;
        do {
            if (*keys++ > *values++) return 3;
        } while (keys != stop);
    }
    return 0;
}

[[noinline]] global u32 short_test(const u32 *keys, const u32 *values, u32 dense) {
    return sample(keys, values, 3, dense) + 4;
}

[[noinline]] global u32 long_test(const u32 *keys, const u32 *values, u32 dense) {
    return sample(keys, values, 25, dense) + 5;
}

global u32 keys[25];
global u32 values[25];

[[noinline, link_name("labeled")]] static i32 labeled(i32 index, const i32 *first, const i32 *last) {
    if (index < 0) goto backward;
    return first[index];
backward:
    return last[index];
}

[[noinline]] global i64 read_signed(i32 index, const i32 *p) {
    return (i64)labeled(index, p, p + 2) + 1i64;
}

[[noinline, link_name("combine")]] static i16 combine(i16 a, u16 b) {
    if (a < 0 && b > 32767) return a;
    return 7;
}

[[noinline]] global i32 separate(const i16 *a, const u16 *b) {
    return (i32)combine(*a, *b) - 1;
}

global i32 test_entry() {
    i32 pair[2] = { -21, -39 };
    i16 left = -32767;
    u16 right = 65535;
    if (read_signed(-1, pair) != -38i64 || read_signed(0, pair) != -20i64) return 9;
    if (separate(&left, &right) != -32768) return 10;
    right = 3;
    if (separate(&left, &right) != 6) return 11;
    if (expand(-400, 6) != -398i64) return 1;
    if (expand(22, -3) != -1i64) return 2;
    if (convert(0x12345678fffffff0u64, 4) != -19i64) return 3;
    if (convert(0xabcdef0100000025u64, -30) != -33i64) return 4;
    if (retain_value(0x100000001u64, 3) != 0x20000000eu64 || trace != 4) return 5;
    keys[0] = values[0] = 4;
    keys[24] = 9;
    if (short_test(keys, values, 0) != 4) return 6;
    if (long_test(keys, values, 0) != 8 || long_test(keys, values, 1) != 8) return 7;
    values[4] = 8;
    if (long_test(keys, values, 0) != 7 || long_test(keys, values, 1) != 6) return 8;
    return 0;
}
