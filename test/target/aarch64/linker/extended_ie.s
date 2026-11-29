// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    adrp x3, _GLOBAL_OFFSET_TABLE_
    add x3, x3, :lo12:_GLOBAL_OFFSET_TABLE_
    movz x2, #:gottprel_g1:datum
    movk x2, #:gottprel_g0_nc:datum
    ldr x2, [x3, x2]
    ldr x1, :gottprel:datum
    cmp x1, x2
    b.ne fail
    mov x3, #0x10000
    add x3, x3, #64
    cmp x3, x2
    cset x0, ne
    b exit
fail:
    mov x0, #1
exit:
    mov x8, #93
    svc #0
.section .tbss,"awT",%nobits
.balign 64
.space 65536
.globl datum
datum: .space 8
