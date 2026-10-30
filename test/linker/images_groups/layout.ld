/* Copyright (C) 2026 Cross contributors */
/* SPDX-License-Identifier: GPL-3.0-or-later */

#define SLOT 0x80100000
image app (.v = 0x80000400, .p = 0) {
    text { *(.text*) };
    data { *(.data*) *(.rodata*) *(.sdata*) };
    [[noload]] bss { *(.bss*) *(.sbss*) *(COMMON) };
    global app_end = .v;
}
image ovl (.v = SLOT, .p = 0) {
    text { *(.text*) };
    data { *(.data*) *(.rodata*) };
    [[noload]] bss { *(.bss*) };
    assert(.v <= SLOT + 0x10000, "overlay too large");
}
