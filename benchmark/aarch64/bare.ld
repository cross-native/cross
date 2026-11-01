/* Copyright (C) 2026 Cross contributors
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

/* QEMU's virt machine loads the image into its RAM at 0x40000000; the
   stack takes 1 MiB above it. */
OUTPUT_ARCH(aarch64)
ENTRY(_start)

SECTIONS
{
    . = 0x40080000;
    .text : { *(.text.boot) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) }
    . = ALIGN(16) + 0x100000;
    stack_top = .;
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame) }
}
