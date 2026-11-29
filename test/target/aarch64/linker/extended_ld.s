// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    adrp x3, _GLOBAL_OFFSET_TABLE_
    add x3, x3, :lo12:_GLOBAL_OFFSET_TABLE_
    .reloc ., R_AARCH64_TLSLD_MOVW_G1, datum
    movz x2, #0, lsl #16
    .reloc ., R_AARCH64_TLSLD_MOVW_G0_NC, datum
    movk x2, #0
    add x2, x3, x2
    ldp x4, x5, [x2]
    .reloc ., R_AARCH64_TLSLD_LD_PREL19, datum
    ldr x1, .
    cmp x1, #1
    b.ne fail
    cmp x1, x4
    b.ne fail
    cbnz x5, fail
    .reloc ., R_AARCH64_TLSLD_MOVW_G1, datum
    movz x0, #0, lsl #16
    .reloc ., R_AARCH64_TLSLD_MOVW_G0_NC, datum
    movk x0, #0
    add x0, x3, x0
    bl __tls_get_addr
    mrs x1, tpidr_el0
    sub x0, x0, x1
    cmp x0, #16
    cset x0, ne
    b exit
fail:
    mov x0, #1
exit:
    mov x8, #93
    svc #0
.section .tbss,"awT",%nobits
.globl datum
datum: .space 8
