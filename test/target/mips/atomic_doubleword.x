// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u64 [[atomic]] cell;

global i32 test_entry() {
    $::atomic_store(&cell, 0x12345678ffffffffu64, $::memory::release);
    if ($::atomic_load(&cell, $::memory::acquire) != 0x12345678ffffffffu64) return 1;
    if ($::atomic_fetch_add(&cell, 1u64, $::memory::seq_cst) != 0x12345678ffffffffu64) return 2;
    u64 expected = 0u64;
    if ($::atomic_compare_exchange(&cell, &expected, 3u64,
            $::memory::seq_cst, $::memory::acquire)) return 3;
    if (expected != 0x1234567900000000u64) return 4;
    if (!$::atomic_compare_exchange(&cell, &expected, 0xfedcba9876543210u64,
            $::memory::seq_cst, $::memory::acquire)) return 5;
    if (cell != 0xfedcba9876543210u64) return 6;
    return 0;
}
