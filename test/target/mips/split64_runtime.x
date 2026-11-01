// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[runtime_only, noinline, link_name("mips_pair_entry")]]
global i32 mips_pair_entry();

global u32 test_entry() {
    if ($::patch(0x1122334455667788u64) != 0x1122334455667788u64) return 2u32;
    return mips_pair_entry() == 0xfffffi32 ? 0u32 : 1u32;
}
