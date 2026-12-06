// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The merge feeds the next inner iteration and supplies the zero-trip result.
[[noinline, runtime_only]]
global u64 join_scores(in const u64 *values, in uptr count, in uptr rows) {
    u64 state = 13u64;
    u64 salt = 5u64;
    for (uptr r = 0; r < rows; ++r) {
        for (uptr i = 0; i < count; ++i) {
            u64 x = values[i] ^ salt;
            if ((x & 4u64) != 0u64) {
                state = (state ^ x) * 3u64;
            } else {
                state += x * 5u64;
            }
        }
        salt = salt + 7u64;
    }
    return state;
}

// The carried index also feeds a native-width arithmetic operation.
[[noinline, runtime_only]]
global u64 indexed_scores(in const u64 *values, in uptr count, in uptr rows) {
    u64 state = 13u64;
    u64 salt = 5u64;
    for (uptr r = 0; r < rows; ++r) {
        for (uptr i = 0; i < count; ++i) {
            u64 x = values[i] ^ salt;
            if ((x & 4u64) != 0u64) {
                state = (state ^ x) * 3u64;
            } else {
                state += x * 5u64;
            }
            state ^= (u64)i;
        }
        salt = salt + 7u64;
    }
    return state;
}

// One conditional path skips the store and rejoins the pointer update.
[[noinline, runtime_only]]
global void raise_equal(in u32 *values, in uptr count, in u32 rows) {
    for (u32 r = 0u32; r < rows; ++r) {
        for (uptr i = 0; i < count; ++i) {
            if (values[i] == r) values[i] = r + 1u32;
        }
    }
}

global u32 test_entry() {
    u64 values[4];
    values[0] = 2u64;
    values[1] = 7u64;
    values[2] = 9223372036854775817u64;
    values[3] = 0u64;
    if (join_scores(0, 0, 5) != 13u64 ||
        indexed_scores(0, 4, 0) != 13u64) return 1u32;
    if (join_scores(&values[0], 4, 3) != 9223372036854802625u64) return 2u32;
    if (indexed_scores(&values[0], 4, 3) != 9223372036854802783u64) return 3u32;
    u32 marks[4];
    marks[0] = 0u32;
    marks[1] = 2u32;
    marks[2] = 5u32;
    marks[3] = 1u32;
    raise_equal(0, 0, 3u32);
    raise_equal(&marks[0], 0, 3u32);
    if (marks[0] != 0u32 || marks[3] != 1u32) return 4u32;
    raise_equal(&marks[0], 4, 3u32);
    if (marks[0] != 3u32 || marks[1] != 3u32 ||
        marks[2] != 5u32 || marks[3] != 3u32) return 5u32;
    return 0u32;
}

global u32 test_main() {
    return test_entry();
}
