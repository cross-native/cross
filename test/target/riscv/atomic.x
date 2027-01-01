// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 [[atomic]] cell;
global u8 [[atomic]] small;
global i32 test_main() {
    cell = 3u32;
    if ($::atomic_fetch_add(&cell, 4u32, $::memory::seq_cst) != 3u32) return 2;
    u32 expected = 7u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 9u32, $::memory::seq_cst, $::memory::acquire)) return 3;
    small = 3u8;
    if ($::atomic_fetch_add(&small, 6u8, $::memory::seq_cst) != 3u8) return 4;
    return cell != 9u32 || small != 9u8;
}
