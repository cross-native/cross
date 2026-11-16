// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Under a speed goal, the latency order of release_mix's release body (its
// second load before the store) costs nothing, while that of its inner loop,
// as unrolled at -O2, needs more moves than the first-pass order. test_entry
// returns zero when every result matches values computed independently;
// latency_regions.cmake checks that the release body keeps its order.

global u16 latency_live[128];
global u32 latency_bits[8];
global u64 latency_source[11];
global u64 latency_destination[11];

[[noinline, runtime_only]]
global u64 release_mix(in u32 pick, in u32 live, in const u64 *source,
                       in u64 *destination, in uptr count, in uptr rounds) {
    const u32 slot = (u32)latency_live[pick & 127u32];
    latency_bits[slot >> 5] =
        latency_bits[slot >> 5] & ~(1u32 << (slot & 31u32));
    const u32 rest = live - 1u32;
    latency_live[pick & 127u32] = latency_live[rest & 127u32];
    u64 result = (u64)(rest * 8u32 + (slot << 3));
    u64 round_value = 0u64;
    uptr round = 0;
    while (round < rounds) {
        u64 salt = round_value;
        uptr index = 0;
        while (index < count) {
            u64 value = (source[index] + salt) ^ 11400714819323198485u64;
            value = value * 6364136223846793005u64;
            destination[index] = value;
            result = result + value;
            salt = salt + 1442695040888963407u64;
            index = index + 1;
        }
        round_value = round_value + 7046029254386353131u64;
        round = round + 1;
    }
    return result;
}

global i32 test_entry() {
    for (u32 k = 0u32; k < 128u32; ++k) {
        latency_live[k] = (u16)((k * 37u32) & 255u32);
    }
    for (u32 k = 0u32; k < 8u32; ++k) latency_bits[k] = 0xffffffffu32;
    for (uptr k = 0; k < 11; ++k) {
        latency_source[k] = (u64)(k + 1) * 0x9e3779b97f4a7c15u64;
    }
    const u64 result = release_mix(77u32, 100u32, &latency_source[0],
                                   &latency_destination[0], 11, 3);
    if (result != 0x768dc7248205ce19u64) return 1;
    if (latency_bits[1] != 0xfffffffdu32 || latency_bits[0] != 0xffffffffu32) {
        return 2;
    }
    if (latency_live[77] != 79u16 || latency_live[99] != 79u16) return 3;
    if (latency_destination[0] != 0x4f5c17a566d501a6u64 ||
        latency_destination[10] != 0xe3acfbaf6ff60dceu64) {
        return 4;
    }
    return 0;
}
