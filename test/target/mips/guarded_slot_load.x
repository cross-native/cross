// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 cells[32];

[[noinline, runtime_only]]
global u32 gather(in u32 index, in u32 mask, in u32 count) {
    u32 sum = 0;
#ifdef FIXED_INDEX
    index = 3;
#endif
    for (u32 j = 0; j < count; ++j) {
        if ((mask & j) != 0u32) sum += cells[index];
        else if (j == mask) cells[index] = j;
        sum ^= j;
    }
    return sum;
}

global f32 float_cells[12];
[[noinline, runtime_only]]
global f32 gather_float(in u32 index, in u32 mask, in u32 count) {
    f32 sum = 0.0f32;
    for (u32 i = 0; i < count; ++i) {
        if (mask & i) sum += float_cells[index];
        else if (i == mask) float_cells[index] = 3.0f32;
    }
    return sum;
}

// A byte before compact_bytes, so that it starts at an odd address.
global u8 compact_lead;
global u8 compact_bytes[128];
global u8 aligned_bytes[128] [[aligned(4)]];
global u8 short_bytes[126] [[aligned(4)]];

// Keep the same load/store control flow for each effective address.
#define EXTENT_CASE(name, object, offset) \
    [[noinline, runtime_only]] \
    global u32 name(in u32 mask, in u32 count) { \
        u32 sum = 0; \
        for (u32 j = 0; j < count; ++j) { \
            if (mask & j) sum += *(u32 *)((u8 *)object + offset); \
            else if (j == mask) *(u32 *)((u8 *)object + offset) = j; \
            sum ^= j; \
        } \
        return sum; \
    }
EXTENT_CASE(first_word, cells, 0)
EXTENT_CASE(last_word, cells, 124)
EXTENT_CASE(past_end, cells, 128)
EXTENT_CASE(before_start, cells, -4)
EXTENT_CASE(misaligned_word, cells, 1)
EXTENT_CASE(partial_word, short_bytes, 124)
EXTENT_CASE(byte_object, compact_bytes, 0)
EXTENT_CASE(aligned_object, aligned_bytes, 0)
#undef EXTENT_CASE

static i32 extent_cases() {
    if (past_end(32, 4) || before_start(32, 4) || misaligned_word(32, 4) ||
        partial_word(32, 4) || byte_object(32, 4)) return 0;
    cells[0] = cells[31] = 7;
    *(u32 *)aligned_bytes = 7;
    return first_word(1, 4) == 8 && last_word(1, 4) == 8 && aligned_object(1, 4) == 8;
}

global i32 test_entry() {
    if (!extent_cases()) return 7;
    // On every iteration the guard skips both the load and the store.
    if (gather(0x10000000u32, 32u32, 4u32) != 0) return 1;
    cells[3] = 7;
    if (gather(3, 1, 4) != 8 || cells[3] != 7) return 2;
    if (gather(3, 0, 1) != 0 || cells[3] != 0) return 3;
    if (gather_float(0x10000000u32, 8, 4) != 0.0f32) return 4;
    float_cells[0] = 1.5f32;
    if (gather_float(0, 1, 4) != 3.0f32) return 5;
    if (gather_float(0, 0, 1) != 0.0f32 || float_cells[0] != 3.0f32) return 6;
    return 0;
}
