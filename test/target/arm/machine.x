// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[naked, clobber("r1", "r2", "r3")]]
global u32 leading(u32 n) {
    $::_clz(n, n);
    $::_ret();
}

[[atomic]] global u64 wide;
[[atomic]] global i32 word = -513;
[[atomic]] global u16 half = 65535u16;
[[atomic]] global u8 byte = 10u8;

global i32 test_main() {
    if (leading(4u32) != 29u32) return 1;
    u32 r;
    $::_rev(r, 0x12345678u32);
    if (r != 0x78563412u32) return 2;
    f64 sum;
    $::_vadd_f64(sum, 1.25, 2.5);
    if (sum != 3.75) return 3;
    if ($::atomic_fetch_add(&half, 2u16, $::memory::acq_rel) != 65535u16 || half != 1u16) return 4;
    if ($::atomic_exchange(&byte, 1u8, $::memory::seq_cst) != 10u8) return 5;
    u8 expected = 2u8;
    if ($::atomic_compare_exchange(&byte, &expected, 4u8, $::memory::acq_rel, $::memory::acquire)) return 6;
    if (expected != 1u8) return 7;
    if (!$::atomic_compare_exchange(&byte, &expected, 3u8, $::memory::seq_cst, $::memory::relaxed)) return 8;
    if (byte != 3u8) return 9;
    word /= -5;
    if (word != 102) return 10;
    word *= 3;
    if (word != 306) return 11;
    const u64 initial = 0x12345678ffffffffu64;
    $::atomic_store(&wide, initial, $::memory::release);
    if ($::atomic_fetch_add(&wide, 1u64, $::memory::relaxed) != initial) return 12;
    if ($::atomic_load(&wide, $::memory::acquire) != initial + 1) return 13;
    u64 before = 0;
    if ($::atomic_compare_exchange(&wide, &before, 0u64, $::memory::acq_rel, $::memory::acquire)) return 14;
    if (before != initial + 1) return 15;
    if (!$::atomic_compare_exchange(&wide, &before, 8u64, $::memory::acq_rel, $::memory::relaxed)) return 16;
    if ($::atomic_exchange(&wide, initial, $::memory::relaxed) != 8) return 17;
    if (wide != initial) return 18;
    wide = 0x100000001u64;
    wide *= 143u64;
    wide /= 11u64;
    return wide != 0xd0000000du64;
}
