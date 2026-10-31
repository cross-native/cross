// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
        .section .text.start,"ax",@progbits
        .globl _start
_start:
        adrp x0, stack_top
        add x0, x0, :lo12:stack_top
        mov sp, x0
        adrp x0, vectors
        add x0, x0, :lo12:vectors
        msr vbar_el1, x0
        isb
        bl test_main
        mov x0, #1
        b finish
        .balign 2048
vectors:
        .rept 16
        b exception
        .space 124
        .endr
exception:
        mrs x0, esr_el1
        lsr x0, x0, #26
        cmp x0, #0x3c
        cset x0, ne
finish:
        adrp x1, exit_block
        add x1, x1, :lo12:exit_block
        str x0, [x1, #8]
        mov w0, #0x18
        hlt #0xf000
        b .
        .data
        .p2align 3
exit_block:
        .xword 0x20026, 0
