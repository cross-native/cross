// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static const u32 successor[11] = {3, 7, 4, 8, 0, 9, 2, 5, 10, 6, 1};
static const f32 scale[4] = {1.0f32, 2.0f32, 4.0f32, 8.0f32};
static const f32 offset[4] = {0.25f32, 0.5f32, 0.75f32, 1.0f32};

[[noinline, runtime_only]] global u32 follow(in const u32 *next, in u32 trips) {
    u32 pos = 0;
    u32 sum = 0;
    for (u32 i = 0; i < trips; ++i) {
        pos = next[pos];
        sum += pos ^ i;
    }
    return sum;
}

[[noinline, runtime_only]] global u32 short_pair(in const u32 *left, in const u32 *right,
                                                 in const u32 *indices, in u32 trips) {
    if (trips > 3) return 0;
    u32 sum = 0;
    for (u32 i = 0; i < trips; ++i) {
        sum += left[indices[i]] + right[indices[i]];
    }
    return sum;
}

[[noinline, runtime_only]] global void project_lanes(in f32 *dst, in f32 x, in f32 y) {
    for (u32 i = 0; i < 4; ++i) {
        f32 t = (((x * offset[i] + scale[i]) / y - x) * y + x) / y;
        dst[i] = (t * y - x) / y + x;
    }
}

[[noinline, runtime_only]] global f32 ordered_samples(
    in const f32 *left, in const f32 *right, in u32 trips, in u32 rounds) {
    f32 total = 0.0f32;
    for (u32 round = 0; round < rounds; ++round) {
        f32 sum = 0.0f32;
        for (u32 i = 0; i < trips; ++i)
            sum = sum + left[i] * 0.5f32 + right[i] * 4.0f32;
        total = total + sum;
    }
    return total;
}

[[noinline, runtime_only]] global u64 serial_rotate(in u64 seed, in u64 trips) {
    u64 result = seed;
    for (u64 i = 0; i < trips; ++i) {
        u64 shift = (i & 15u64) + 1u64;
        result = ((result << shift) | (result >> (64u64 - shift))) ^ (i + 123456789012345u64);
        result *= 987654321987654321u64;
    }
    return result;
}

[[noinline, runtime_only]] global u32 checksum_blocks(in const u32 *values, in u32 hash) {
    for (u32 i = 0; i < 48u32; ++i) {
        hash = hash * 17u32 + values[i];
    }
    return hash;
}

[[noinline, runtime_only]] global u32 checksum_with_tail(in const u32 *values, in u32 hash) {
    for (u32 i = 0; i < 47u32; ++i) {
        hash = hash * 17u32 + values[i];
    }
    return hash;
}

[[noinline, runtime_only]] global u64 weighted_words(in const u64 *words, in u64 count) {
    u64 sum = 0;
    for (u64 i = 0; i < count; ++i) {
        const u64 word = words[i];
        if (word < 0x8000000000000000u64) {
            sum += word * 5u64;
        } else {
            sum += word ^ 0xa5278eb39c10456du64;
        }
    }
    return sum;
}

global i32 test_entry() {
    static const u32 sums[10] = {0, 3, 12, 20, 22, 25, 25, 40, 41, 51};
    static const u32 pairs[10] = {0, 16, 26, 26, 0, 0, 0, 0, 0, 0};
    for (u32 i = 0; i < 10; ++i) {
        if (follow(successor, i) != sums[i]) return 1;
        if (short_pair(successor, successor, successor, i) != pairs[i]) return 2;
    }
    static const f32 left[11] = {
        33554432.0f32, 2.0f32, -33554432.0f32, 8.0f32, 2.0f32, -4.0f32,
        0.0f32, 16.0f32, -8.0f32, 6.0f32, 2.0f32,
    };
    static const f32 right[11] = {
        0.25f32, 0.0f32, 0.25f32, 0.0f32, -0.25f32, 0.0f32,
        0.25f32, 0.25f32, 0.0f32, 0.5f32, -0.25f32,
    };
    static const f32 ordered[12] = {
        0.0f32, 33554432.0f32, 33554432.0f32, 2.0f32, 10.0f32, 10.0f32,
        6.0f32, 8.0f32, 26.0f32, 18.0f32, 28.0f32, 28.0f32,
    };
    static const u64 rotated[8] = {
        0x68afd291ca4e1234u64, 0x3662485ac4c9c8c1u64,
        0xcd89ee17d4916f1eu64, 0xf31266bd6f45c27du64,
        0x4c559d9503845eb3u64, 0xfee77b0c5e5faed4u64,
        0xcab3f405d7bc08f1u64, 0x09d3bef8173db57au64,
    };
    for (u32 i = 0; i < 12u32; ++i) {
        if (ordered_samples(left, right, i, 2u32) != ordered[i]) return 3;
    }
    for (u32 i = 0; i < 8u32; ++i) {
        if (serial_rotate(rotated[0], i) != rotated[i]) return 4;
    }
    u32 entries[48];
    for (u32 i = 0; i < 48u32; ++i) {
        entries[i] = (i * 5u32 + 3u32) ^ (i << 2);
    }
    if (checksum_blocks(entries, 0xa5123c45u32) != 0x61550abdu32) return 5;
    if (checksum_with_tail(entries, 0xa5123c45u32) != 0x6f231ebbu32) return 7;
    static const u64 words[11] = {
        0u64, 1u64, 0x7fffffffffffffffu64, 0x8000000000000000u64, 4u64,
        0xfffffffffffffffeu64, 12u64, 0x5555555555555555u64,
        0xaaaaaaaaaaaaaaaau64, 0x123456789abcdef0u64, 3u64,
    };
    if (weighted_words(words, 0u64) != 0u64 ||
        weighted_words(words, 3u64) != 0x8000000000000000u64 ||
        weighted_words(words, 8u64) != 0xaaaaaaaaaaaaaaf9u64 ||
        weighted_words(words, 11u64) != 0x153d7f1ee715f57fu64) return 6;
    f32 output[4];
    project_lanes(output, 4.0f32, 2.0f32);
    return output[0] != 1.0f32 || output[1] != 2.0f32 ||
           output[2] != 3.5f32 || output[3] != 6.0f32;
}
