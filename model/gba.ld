/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(gba)]] (.v = 0x08000004) {
    [[keep]] logo { *:*(optional(.gba.logo)) };
    .v = 0x080000c0;
    .p = .v;
    text {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame)
    };

    .v = 0x03000000;
    [[align(4)]] iwram {
        global __iwram_start = .;
        *:*(.iwram .iwram.*)
        . = align(., 4);
        global __iwram_end = .;
    };
    global __iwram_load = app.iwram.p;
    [[align(4)]] data {
        global __data_start = .;
        *:*(.data .data.* .gnu.linkonce.d.*)
        . = align(., 4);
        global __data_end = .;
    };
    global __data_load = app.data.p;
    [[noload, align(4)]] bss {
        global __bss_start = .;
        *:*(.bss .bss.* .gnu.linkonce.b.* COMMON)
        . = align(., 4);
        global __bss_end = .;
    };
    global __stack_top = 0x03007f00;
    assert(.v <= __stack_top, "GBA internal RAM overflow");

    .v = 0x02000000;
    [[noload, align(4)]] ebss {
        global __ebss_start = .;
        *:*(.ewram.bss .ewram.bss.*)
        . = align(., 4);
        global __ebss_end = .;
    };
    [[align(4)]] ewram {
        global __ewram_start = .;
        *:*(.ewram .ewram.*)
        . = align(., 4);
        global __ewram_end = .;
    };
    global __ewram_load = app.ewram.p;
    assert(.v <= 0x02040000, "GBA external RAM overflow");
}
