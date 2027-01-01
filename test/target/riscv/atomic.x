// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u32 [[atomic]] cell;
struct Bytes { u8 before; u8 [[atomic]] small; u8 after; };
global struct Bytes bytes;
global i32 [[atomic]] signed_cell;

global i32 test_main() {
    cell = 3u32;
    if ($::atomic_fetch_add(&cell, 4u32, $::memory::seq_cst) != 3u32) return 2;
    u32 expected = 7u32;
    if (!$::atomic_compare_exchange(&cell, &expected, 9u32, $::memory::seq_cst, $::memory::acquire)) return 3;
    bytes.before = 0x81u8;
    bytes.small = 3u8;
    bytes.after = 0x19u8;
    if ($::atomic_fetch_add(&bytes.small, 6u8, $::memory::seq_cst) != 3u8) return 4;
    if (cell != 9u32 || bytes.small != 9u8) return 5;
    signed_cell = -23;
    signed_cell *= 4;
    if (signed_cell != -92) return 6;
    signed_cell /= -7;
    if (signed_cell != 13) return 7;
    signed_cell %= 5;
    if (signed_cell != 3) return 8;
    u8 value = 7u8;
    if ($::atomic_compare_exchange(&bytes.small, &value, 0u8, $::memory::seq_cst, $::memory::acquire)) return 9;
    if (value != 9u8 || bytes.small != 9u8) return 10;
    if (!$::atomic_compare_exchange(&bytes.small, &value, 0u8, $::memory::seq_cst, $::memory::acquire)) return 11;
    return bytes.before != 0x81u8 || bytes.small != 0u8 || bytes.after != 0x19u8;
}
