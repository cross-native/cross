/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(nro)]] (.v = 0) {
    header {
        global __image_start = .;
        . = 0xc0;
    };
    code {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        . = align(., 4096);
    };
    [[align(4096)]] rodata {
        *:*(optional(.rodata) .rodata.* .gnu.linkonce.r.* optional(.eh_frame))
        *:*(.hash .gnu.hash)
        . = align(., 8);
        global __rela_start = .;
        *:*(.rela.dyn)
        global __rela_end = .;
    };
    [[align(8)]] dynsym { *:*(.dynsym) };
    dynstr { *:*(.dynstr) };
    [[align(4096)]] data {
        *:*(.dynamic)
        *:*(.data .data.* .gnu.linkonce.d.* optional(.got))
        . = align(., 4096);
    };
    [[align(4096), noload]] bss {
        . = . + 0x200;
        *:*(.bss .bss.* .gnu.linkonce.b.* optional(COMMON))
        . = align(., 4096);
    };
    [[keep]] icon { *:*(optional(.nro.icon)) };
}
