/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(psexe)]] (.v = 0x80010000) {
    program {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        *:*(optional(.rodata) .rodata.* .gnu.linkonce.r.* optional(.eh_frame))
        *:*(.data .data.* .gnu.linkonce.d.*)
        . = align(., 16);
        global _gp = . + 0x7ff0;
        *:*(optional(.sdata) .sdata.*)
        . = align(., 2048);
    };
    [[noload]] bss {
        global __bss_start = .;
        *:*(optional(.sbss) .sbss.* optional(.scommon))
        *:*(.bss .bss.* .gnu.linkonce.b.* optional(COMMON))
        . = align(., 4);
        global __bss_end = .;
    };
    global __stack_top = 0x801fff00;
    assert(.v <= __stack_top, "PlayStation RAM overflow");
}
