// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    adr x1, _start
here:
    movz x2, #:prel_g0:_start
    adr x3, here
    add x3, x3, x2
    cmp x1, x3
    b.ne fail
base:
    movz x2, #:prel_g3:_start
    movk x2, #:prel_g2_nc:_start+4
    movk x2, #:prel_g1_nc:_start+8
    movk x2, #:prel_g0_nc:_start+12
    adr x3, base
    add x3, x3, x2
    cmp x1, x3
    b.ne fail
    movz x2, #:prel_g3:_start
    cmn x2, #1
    b.ne fail
    movz x2, #:prel_g2:_start
    movz x2, #:prel_g1:_start
    mov x0, #0
    b exit
fail:
    mov x0, #1
exit:
    mov x8, #93
    svc #0
