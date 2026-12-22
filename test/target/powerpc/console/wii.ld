/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(dol)]] (.v = 0x80003100) {
    text { *(.text) };
    [[align(32)]] rodata { *(.rodata*) };
    [[align(32)]] sdata2 { *(.sdata2*) };
    [[align(32)]] sdata { *(.sdata*) };
    [[align(32), noload]] sbss { global __bss_start = .; *(.sbss*) };
    [[noload]] bss { *(.bss*) . = align(., 32); global _end = .; };
    .v = 0x90000000;
    mem2 { *(.text.mem2) };
}
