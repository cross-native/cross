// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// The entry that the small-data startup calls, with the jump tables of the
// other unit (switch/tables.x) in a data base.
global i32 test_entry();

global u32 small_data_check(in u32 round) {
    return test_entry() == 0 && round < 3u32 ? 1u32 : 0u32;
}
