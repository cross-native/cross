// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef STRIDE
#define STRIDE 32760
#endif

// On VR4300 the two store offsets after the step would be STRIDE and
// STRIDE + 7, in endian-dependent order. Both must fit signed 16 bits.
[[noinline, runtime_only]]
global void copy_sparse(in u8 *to, in const u8 *from, in u8 *limit) {
    if (to > limit) {
        do {
            $::memcpy(to, from, 8);
            from -= STRIDE;
            to -= STRIDE;
        } while (to > limit);
    }
}

static u8 src[2 * STRIDE + 16];
static u8 dst[2 * STRIDE + 16];

global i32 test_entry() {
    for (uptr k = 0; k <= 2; ++k) {
        for (uptr j = 0; j < 10; ++j) {
            src[k * STRIDE + 1 + j] = (u8)(k * 47 + j);
            dst[k * STRIDE + 2 + j] = 99;
        }
    }
    copy_sparse(dst + 2 * STRIDE + 3, src + 2 * STRIDE + 1, dst + 3);
    for (uptr k = 0; k <= 2; ++k) {
        for (uptr j = 0; j < 10; ++j) {
            u8 want = (k && j >= 1 && j <= 8) ? (u8)(k * 47 + j - 1) : 99u8;
            if (dst[k * STRIDE + 2 + j] != want) return 1;
        }
    }
    return 0;
}
