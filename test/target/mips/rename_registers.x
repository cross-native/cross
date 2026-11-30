// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Loads that allocation packs into few registers, so that each load writes
// the register that an operation before it reads: the last row of a 4x4
// matrix translated by the three rows above it, in f32 and in f64 (an FR=0
// register pair each), three weighted rows added into a fourth, and a sum
// of products of words. test_entry calls the f64 translation and the sum
// directly, so they take only registers their callers see them change
// (-fipa-ra), and the others through pointers. It returns zero when every
// result matches values computed by hand; rename_registers.cmake checks
// that with -frename-registers fewer loads are read right after them.

[[noinline, runtime_only]]
global void translate_rows(in f32 *m, in f32 x, in f32 y, in f32 z) {
    for (i32 i = 0; i < 4; ++i) {
        m[12 + i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
    }
}

[[noinline, runtime_only]]
global void translate_rows_wide(in f64 *m, in f64 x, in f64 y, in f64 z) {
    for (i32 i = 0; i < 4; ++i) {
        m[12 + i] = m[i] * x + m[4 + i] * y + m[8 + i] * z + m[12 + i];
    }
}

[[noinline, runtime_only]]
global void add_weighted(in f32 *p, in f32 x, in f32 y, in f32 z) {
    p[9] = ((p[0] * x + p[3] * y) + p[6] * z) + p[9];
    p[10] = ((p[1] * x + p[4] * y) + p[7] * z) + p[10];
    p[11] = ((p[2] * x + p[5] * y) + p[8] * z) + p[11];
}

[[noinline, runtime_only]]
global u32 fold_words(in const u32 *a, in const u32 *b, in u32 x, in u32 y) {
    u32 sum = 0u32;
    for (i32 i = 0; i < 6; ++i) {
        sum = sum + ((a[i] ^ x) + (a[i + 6] >> 3)) * (b[i] | y);
    }
    return sum;
}

// The fence ends a scheduling region while the second load still has
// a reader in the next region.
[[noinline, runtime_only]]
global u32 read_across_fence(in const u32 *a, in u32 *dest, in u32 seed) {
    u32 first = a[0];
    u32 held = a[1];
    *dest = (first + seed) ^ (held << 1);
    $::atomic_signal_fence($::memory::acq_rel);
    return held + *dest;
}

global void (*translate_entry)(in f32 *m, in f32 x, in f32 y, in f32 z) =
    translate_rows;
global void (*weighted_entry)(in f32 *p, in f32 x, in f32 y, in f32 z) =
    add_weighted;

global i32 test_entry() {
    f32 m[16];
    f64 w[16];
    for (i32 i = 0; i < 16; ++i) {
        m[i] = (f32)(i + 1);
        w[i] = (f64)(i + 1);
    }
    // Row 3 plus 2 * row 0 + 0.5 * row 1 - row 2.
    translate_entry(&m[0], 2.0f32, 0.5f32, -1.0f32);
    if (m[12] != 8.5f32 || m[13] != 11.0f32 || m[14] != 13.5f32 ||
        m[15] != 16.0f32) {
        return 1;
    }
    if (m[0] != 1.0f32 || m[11] != 12.0f32) return 2;
    translate_rows_wide(&w[0], 2.0, 0.5, -1.0);
    if (w[12] != 8.5 || w[13] != 11.0 || w[14] != 13.5 || w[15] != 16.0) {
        return 3;
    }
    f32 p[12];
    for (i32 i = 0; i < 12; ++i) p[i] = (f32)(i + 1);
    weighted_entry(&p[0], 2.0f32, 0.5f32, -1.0f32);
    if (p[9] != 7.0f32 || p[10] != 9.5f32 || p[11] != 12.0f32 ||
        p[8] != 9.0f32) {
        return 4;
    }
    u32 a[12];
    u32 b[6];
    for (u32 i = 0u32; i < 12u32; ++i) a[i] = 0x01010101u32 * (i + 1u32);
    for (u32 i = 0u32; i < 6u32; ++i) b[i] = 3u32 * i;
    // sum over i of ((a[i] ^ 5) + (a[i + 6] >> 3)) * (b[i] | 1).
    if (fold_words(&a[0], &b[0], 5u32, 1u32) != 0x1b7b7b08u32) return 5;
    u32 result;
    if (read_across_fence(&a[0], &result, 7) != 0x0707070eu32 ||
        result != 0x0505050cu32) return 6;
    return 0;
}
