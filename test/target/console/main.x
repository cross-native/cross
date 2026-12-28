// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
global volatile u32 seed = 23;
global volatile u32 scratch[9];
global volatile u32 *volatile slot = &scratch[8];
global u32 mix(u64 n) {
    return (u32)(n >> 32) ^ (u32)n ^ 0x734752acu32;
}
global u32 (*volatile apply)(u64) = mix;
global u32 ENTRY() {
    if (*slot) return 1;
    *slot = apply(0xabcde12345678901u64 + seed);
    return scratch[8];
}
