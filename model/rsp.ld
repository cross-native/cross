/* Copyright (C) 2027 Cross contributors
   SPDX-License-Identifier: GPL-3.0-or-later */

image imem (.v = 0x1000, .p = 0) {
    text { *:*(optional(.text.start)) *:*(.text .text.*) };
    assert(.v <= 0x2000, "RSP IMEM exceeds 4096 bytes");
}
image dmem (.v = 0, .p = 0) {
    data { *:*(optional(.rodata.cst16)) *:*(.sdata*) *:*(.rodata* .data*) };
    [[noload]] bss { *:*(.sbss* .bss* optional(COMMON)) };
    assert(.v <= 0x1000, "RSP DMEM exceeds 4096 bytes");
}
