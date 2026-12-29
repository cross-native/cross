// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[noinline]] global f32 single_literal() {
    return 1.00001f32;
}

[[noinline]] global f64 double_literal() {
    return -1.5f64;
}

global u32 test_entry() {
    if ((u32)(single_literal() * 8388608.0f32) != 8388692u32) return 1u32;
    if ((i32)(double_literal() * 2.0f64) != -3) return 2u32;
    return 0u32;
}
