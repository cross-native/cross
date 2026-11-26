// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#ifndef TEST_ABI
#define TEST_ABI "sysv_abi"
#endif

[[abi(TEST_ABI), noinline]]
static u64 add_select(in u64 a, in u64 b, in u32 c) {
    u64 sum = a + b;
    return c == 0u32 ? sum + 1u64 : sum;
}

global i32 cmov_add_entry() {
    if (add_select(19u64, 23u64, 1u32) != 42u64) return 1;
    if (add_select(19u64, 23u64, 0u32) != 43u64) return 2;
    return 0;
}
