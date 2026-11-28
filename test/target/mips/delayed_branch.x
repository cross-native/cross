// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 delayed_branch(in u32 tag, in u32 base) {
    u32 adjusted = base + tag;
    if (tag == 0u32) return adjusted + 1u32;
    return adjusted - 1u32;
}

global i32 test_entry() {
    return delayed_branch(0u32, 10u32) == 11u32 &&
           delayed_branch(3u32, 10u32) == 12u32 ? 0 : 1;
}
