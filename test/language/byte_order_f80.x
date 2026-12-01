// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

typedef f80 extended [[byte_order("big")]];

global volatile extended sample = 1.0f80;

[[noinline]] global f80 ordered_extended_load(in const volatile extended *p) { return *p; }
[[noinline]] global void ordered_extended_store(in volatile extended *p, in f80 value) { *p = value; }

global i32 test_entry() {
    const volatile u8 *bytes = (const volatile u8 *)&sample;
    if (bytes[0] != 0x3Fu8 || bytes[1] != 0xFFu8 || bytes[2] != 0x80u8) return 1;
    if (ordered_extended_load(&sample) != 1.0f80) return 2;
    ordered_extended_store(&sample, 1.5f80);
    if (bytes[0] != 0x3Fu8 || bytes[1] != 0xFFu8 || bytes[2] != 0xC0u8) return 3;
    if (sample != 1.5f80) return 4;
    volatile extended local = sample;
    if (local != 1.5f80) return 5;
    return 0;
}
