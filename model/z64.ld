/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(z64)]] (.v = 0x10000040, .p = 0x40) {
    [[keep]] ipl3 { *:*(optional(.n64.ipl3)) };
    .v = 0x80000400;
    .p = 0x1000;
    program {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        *:*(optional(.rodata) .rodata.* .gnu.linkonce.r.* optional(.eh_frame))
        *:*(.data .data.* .gnu.linkonce.d.*)
        . = align(., 16);
        global _gp = . + 0x7ff0;
        *:*(optional(.sdata) .sdata.*)
        . = align(., 16);
    };
    [[noload]] bss {
        global __bss_start = .;
        *:*(optional(.sbss) .sbss.* optional(.scommon))
        *:*(.bss .bss.* .gnu.linkonce.b.* optional(COMMON))
        . = align(., 16);
        global __bss_end = .;
    };
    global __stack_top = 0x80400000;
    assert(.v <= __stack_top, "N64 RAM overflow");
    .v = 0x10000000 + .p;
    [[keep]] rom {
        global __rom_start = .;
        *:*(.rom .rom.*)
        global __rom_end = .;
    };
}
