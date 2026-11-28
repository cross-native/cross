// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

static volatile bool enabled;

[[noinline]] global u32 select_parameter(in const bool choice, in u32 a, in u32 b) {
    return choice ? a : b;
}

[[noinline]] global u32 select_volatile(in u32 a, in u32 b) {
    return enabled ? a : b;
}

global u32 test_entry() {
    enabled = (bool)0u8;
    if (select_volatile(17u32, 42u32) != 42u32) return 1u32;
    enabled = (bool)1u8;
    if (select_volatile(17u32, 42u32) != 17u32) return 2u32;
    if (select_parameter((bool)0u8, 17u32, 42u32) != 42u32) return 3u32;
    if (select_parameter((bool)1u8, 17u32, 42u32) != 17u32) return 4u32;
    return 0u32;
}
