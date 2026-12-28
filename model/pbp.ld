/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
image app [[format(pbp)]] (.v = 0x08804000) {
    [[name(".text"), align(16)]] code {
        KEEP(*:*(.init))
        *:*(.text .text.* .gnu.linkonce.t.*)
    };
    [[name(".rodata.sceModuleInfo"), align(4)]] module {
        u16(0); u16(0x0100);
        text("Cross"); pad(app.module.v + 32);
        u32(_gp);
        u32(app.exports.v); u32(app.exports.v + app.exports.size);
        u32(app.imports.v); u32(app.imports.v + app.imports.size);
    };
    [[name(".lib.ent"), align(4)]] exports {
        u32(0); u16(0); u16(0x8000);
        u8(4); u8(1); u16(1); u32(app.names.v);
    };
    [[name(".lib.stub"), align(4), keep]] imports { *:*(optional(.lib.stub) .lib.stub.*) };
    [[name(".rodata.sceResident"), align(4)]] names {
        u32(0xd632acdb); u32(0xf01d73a7); u32(_start); u32(app.module.v);
    };
    [[name(".rodata"), align(16)]] rodata {
        *:*(optional(.rodata) .rodata.* .gnu.linkonce.r.* optional(.eh_frame))
    };
    [[name(".data"), align(16)]] data {
        *:*(.data .data.* .gnu.linkonce.d.* optional(.got))
        . = align(., 16);
        global _gp = . + 0x7ff0;
        *:*(optional(.sdata) .sdata.*)
        . = align(., 16);
    };
    [[name(".bss"), align(16), noload]] bss {
        *:*(optional(.sbss) .sbss.* optional(.scommon))
        *:*(.bss .bss.* .gnu.linkonce.b.* optional(COMMON))
        . = align(., 16);
    };
    assert(.v <= 0x0a000000, "PSP user memory overflow");
    [[keep]] icon0 { *:*(optional(.pbp.icon0)) };
    [[keep]] icon1 { *:*(optional(.pbp.icon1)) };
    [[keep]] pic0 { *:*(optional(.pbp.pic0)) };
    [[keep]] pic1 { *:*(optional(.pbp.pic1)) };
}
