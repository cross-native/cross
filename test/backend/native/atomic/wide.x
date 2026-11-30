// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

global u128 [[atomic]] pair_cell;
global const u128 [[atomic]] initial_pair = (u128)9 << 64;
$::static_assert($::atomic_is_lock_free(u128), "two-word integer");
$::static_assert(!$::atomic_is_lock_free(f128), "binary128");

[[noinline]] static u128 change(in u128 next) {
    return $::atomic_exchange(&pair_cell, next, $::memory::acq_rel);
}

[[noinline]] static bool compare(inout u128 expected, in u128 next) {
    return $::atomic_compare_exchange(&pair_cell, &expected, next,
                                      $::memory::acq_rel, $::memory::acquire);
}

[[noinline]] static u128 read_pair() {
    return $::atomic_load(&pair_cell, $::memory::acquire);
}

#ifdef AARCH64_WIDE_ATOMICS
[[abi("aapcs64")]] global u32 test_main() {
#else
[[abi("sysv_abi")]] global u32 test_main() {
#endif
    u128 first = ((u128)23 << 64) | 0xffffffffffffffffu64;
    u128 second = (u128)24 << 64;
    if ($::atomic_load(&initial_pair, $::memory::relaxed) != (u128)9 << 64) return 11;
    $::atomic_store(&pair_cell, first, $::memory::release);
    if (read_pair() != first) return 1;
    if ($::atomic_fetch_add(&pair_cell, 1, $::memory::relaxed) != first) return 2;
    if (read_pair() != second) return 3;
    if (change(first) != second) return 4;
    u128 expected = (first ^ ((u128)1 << 64));
    if (compare(expected, second) || expected != first || read_pair() != first) return 5;
    expected = first ^ 1;
    if (compare(expected, second) || expected != first || read_pair() != first) return 6;
    if (!compare(expected, second) || expected != first || read_pair() != second) return 7;
    if (($::atomic_fetch_sub(&pair_cell, 1, $::memory::acquire)) != second) return 8;
    if ((pair_cell &= ((u128)0xffff << 64) | 3) != (((u128)23 << 64) | 3)) return 9;
    if ((pair_cell *= 2) != (((u128)46 << 64) | 6)) return 10;
    return 0;
}
