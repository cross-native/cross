/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* bare-n64.ld with .bss at a low half of 0x8000, as hot_cold_pairs.ld
 * places it for o32.
 */
OUTPUT_ARCH(mips)
ENTRY(_start)

SECTIONS
{
    . = 0xffffffff80100000;
    .text : { *(.text.boot) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss 0xffffffff80208000 (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    /DISCARD/ : {
        *(.comment) *(.note*) *(.eh_frame)
        *(.MIPS.abiflags) *(.MIPS.options) *(.reginfo) *(.pdr)
    }
}
