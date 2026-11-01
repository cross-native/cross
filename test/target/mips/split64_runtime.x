// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline, link_name("mips_pair_entry")]]
global i32 mips_pair_entry();

global u32 test_entry() {
    return mips_pair_entry() == 0xfffffi32 ? 0u32 : 1u32;
}
