/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * GameCube and Wii: one image in MEM1. Keep all zero fill after
 * the initialized sections, including the two small-data areas.
 */
image app [[format(dol)]] (.v = 0x80003100) {
    [[align(32)]] text {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        KEEP(*:*(.fini))
    };
    [[align(32)]] rodata {
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame .gcc_except_table*)
    };
    [[align(32)]] sdata2 { *:*(.sdata2 .sdata2.* .gnu.linkonce.s2.*) };
    [[align(32)]] data {
        *:*(.data .data.* .gnu.linkonce.d.*)
        KEEP(*:*(.init_array .init_array.* .fini_array .fini_array.*))
    };
    [[align(32)]] sdata { *:*(.sdata .sdata.* .gnu.linkonce.s.*) };
    [[align(32), noload]] sbss {
        global __bss_start = .;
        *:*(.sbss .sbss.* .gnu.linkonce.sb.*)
    };
    [[noload]] sbss2 { *:*(.sbss2 .sbss2.* .gnu.linkonce.sb2.*) };
    assert(app.sbss.v + app.sbss.size - app.sdata.v <= 65536, "DOL writable small data exceeds 64 KiB");
    assert((app.sbss2.size ? .v : app.sdata2.v + app.sdata2.size) - app.sdata2.v <= 65536,
           "DOL constant small data exceeds 64 KiB");
    [[noload]] bss {
        *:*(.bss .bss.* .gnu.linkonce.b.* COMMON)
        . = align(., 32);
        global _end = .;
    };
}
