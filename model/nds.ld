/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(nds)]] (.v = 0x02000000) {
    program {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame)
        *:*(.data .data.* .gnu.linkonce.d.*)
        . = align(., 4);
    };
    .v = 0x01000000;
    [[align(4)]] itcm {
        global __itcm_start = .;
        *:*(.itcm .itcm.*)
        . = align(., 4);
        global __itcm_end = .;
    };
    global __itcm_load = app.itcm.p;
    assert(.v <= 0x01008000, "DS ITCM overflow");
    .v = 0x03000000;
    [[align(4)]] dtcm {
        global __dtcm_start = .;
        *:*(.dtcm .dtcm.*)
        . = align(., 4);
        global __dtcm_end = .;
    };
    global __dtcm_load = app.dtcm.p;
    global __stack_top = 0x03003e00;
    assert(.v <= __stack_top, "DS DTCM overflow");

    .v = .p;
    [[noload, align(4)]] bss {
        global __bss_start = .;
        *:*(.bss .bss.* .gnu.linkonce.b.* COMMON)
        . = align(., 4);
        global __bss_end = .;
    };
    assert(.v <= 0x023ff000, "DS main RAM overflow");
    .v = 0x03800000;
    .p = .v;
    [[keep]] arm7 { *:*(optional(.nds.arm7)) };
}
