/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(3dsx)]] (.v = 0) {
    [[align(4096)]] code {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        . = align(., 4096);
    };
    [[align(4096)]] rodata {
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame)
        . = align(., 4096);
    };
    [[align(4096)]] data {
        *:*(.data .data.* .gnu.linkonce.d.* .got)
        . = align(., 4096);
    };
    [[align(4096), noload]] bss {
        *:*(.bss .bss.* .gnu.linkonce.b.* COMMON)
        . = align(., 4096);
    };
}
