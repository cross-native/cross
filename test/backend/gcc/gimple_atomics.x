// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "../native/atomic/runtime.x"

typedef u32 *Pointer;
static Pointer [[atomic]] selected;
static u32 first;
static u32 second;
static i8 [[atomic]] small;
static i64 [[atomic]] wide;

global u32 test_entry() {
    if (atomic_entry() != 35) return 1u32;
    $::atomic_store(&small, -100i8, $::memory::release);
    if ($::atomic_fetch_add(&small, 9i8, $::memory::relaxed) != -100i8 ||
        $::atomic_load(&small, $::memory::acquire) != -91i8) return 2u32;
    $::atomic_store(&wide, -50000000000i64, $::memory::release);
    if ($::atomic_exchange(&wide, -17i64, $::memory::seq_cst) != -50000000000i64)
        return 3u32;
    if ((wide /= 2i64) != -8i64 || (wide >>= 2u32) != -2i64) return 4u32;
    $::atomic_store(&selected, &first, $::memory::release);
    if ($::atomic_exchange(&selected, &second, $::memory::acq_rel) != &first)
        return 5u32;
    Pointer expected = &first;
    if ($::atomic_compare_exchange(&selected, &expected, &first,
            $::memory::seq_cst, $::memory::acquire) || expected != &second) return 6u32;
    if (!$::atomic_compare_exchange(&selected, &expected, &first,
            $::memory::seq_cst, $::memory::acquire)) return 7u32;
    if ($::atomic_load(&selected, $::memory::acquire) != &first) return 8u32;
    return 0u32;
}
