// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[abi("user_counted")]] global u32 observe_shadow(f32 first, ...);

global u32 test_entry() {
    return observe_shadow(-7.25f32, 0x13579bdfu32);
}
