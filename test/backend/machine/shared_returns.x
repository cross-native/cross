// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global volatile u32 frame_choice;
global u64 frame_value();

[[noinline]]
global u64 frame_return() {
    register u64 a "rbx" = frame_value();
    register u64 b "r12" = a + 7u64;
    volatile u64 keep[8];
    keep[0] = a + 1u64;
    keep[7] = b + 2u64;
    if (frame_choice == 0u32) return a + keep[7];
    if (frame_choice == 1u32) return b ^ keep[0];
    return keep[0] + keep[7];
}
