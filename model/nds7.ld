/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image arm7 [[format(nds7)]] (.v = 0x03800000) {
    program {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame)
        *:*(.data .data.* .gnu.linkonce.d.*)
        . = align(., 4);
    };
    [[noload, align(4)]] bss {
        global __bss_start = .;
        *:*(.bss .bss.* .gnu.linkonce.b.* COMMON)
        . = align(., 4);
        global __bss_end = .;
    };
    global __stack_top = 0x0380fd80;
    assert(.v <= __stack_top, "DS ARM7 RAM overflow");
}
