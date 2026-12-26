/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Wii U executable. The loader moves three areas independently.
 */
image app [[format(rpx)]] (.v = 0x02000000) {
    [[align(32), name(".text")]] code {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
        KEEP(*:*(.fini))
    };
    .v = 0x10000000;
    [[align(32), name(".rodata")]] rodata {
        *:*(.rodata .rodata.* .gnu.linkonce.r.* .eh_frame .gcc_except_table*)
    };
    [[align(32), name(".sdata2")]] sdata2 {
        *:*(.sdata2 .sdata2.* .gnu.linkonce.s2.*)
        *:*(.sbss2 .sbss2.* .gnu.linkonce.sb2.*)
    };
    [[align(32), name(".data")]] data {
        *:*(.data .data.* .gnu.linkonce.d.* .got .got2)
        KEEP(*:*(.init_array .init_array.* .fini_array .fini_array.*))
    };
    [[align(32), name(".sdata")]] sdata { *:*(.sdata .sdata.* .gnu.linkonce.s.*) };
    [[noload, name(".sbss")]] sbss { *:*(.sbss .sbss.* .gnu.linkonce.sb.*) };
    assert(app.sbss.v + app.sbss.size - app.sdata.v <= 65536, "RPX writable small data exceeds 64 KiB");
    assert(app.sdata2.size <= 65536, "RPX constant small data exceeds 64 KiB");
    [[noload, name(".bss")]] bss { *:*(.bss .bss.* .gnu.linkonce.b.* COMMON) };
    .v = 0xc0000000;
    [[align(16)]] imports { *:*(.fimport_* .dimport_*) };
}
