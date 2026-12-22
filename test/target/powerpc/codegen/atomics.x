// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

[[atomic]] global u32 data = 0u32;
struct Cells {
    [[atomic]] u8 a;
    [[atomic]] u8 b;
    [[atomic]] u8 c;
    [[atomic]] u8 d;
    [[atomic]] u16 e;
    [[atomic]] u16 f;
};
global struct Cells cells = {3u8, 4u8, 5u8, 6u8, 255u16, 32768u16};

global i32 test() {
    if ($::atomic_fetch_add(&data, 99u32, $::memory::seq_cst) != 0u32) return 1;
    u32 a = 20u32;
    if ($::atomic_compare_exchange(&data, &a, 5u32, $::memory::seq_cst, $::memory::acquire)) return 2;
    if (a != 99u32) return 3;
    if (!$::atomic_compare_exchange(&data, &a, 5u32, $::memory::seq_cst, $::memory::acquire)) return 4;
    if ($::atomic_load(&data, $::memory::acquire) != 5u32) return 5;
    if ($::atomic_fetch_xor(&cells.c, 255u8, $::memory::relaxed) != 5u8) return 6;
    if (cells.c != 250u8 || cells.a != 3u8 || cells.b != 4u8 || cells.d != 6u8) return 7;
    if ($::atomic_fetch_add(&cells.f, 1u16, $::memory::seq_cst) != 32768u16) return 8;
    if (cells.e != 255u16 || cells.f != 32769u16) return 9;
    return 0;
}
