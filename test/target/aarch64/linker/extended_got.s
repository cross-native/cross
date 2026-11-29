// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    adr x1, value
    ldr x2, :got:value
    cmp x1, x2
    b.ne fail
    adrp x3, _GLOBAL_OFFSET_TABLE_
    ldr x2, [x3, :gotpage_lo15:value]
    cmp x1, x2
    b.ne fail
    adr x4, got_offset
    ldrsw x2, [x4]
    add x4, x4, x2
    ldur x2, [x4, #-4]
    cmp x1, x2
    b.ne fail
    adr x4, fn_offset
    ldrsw x2, [x4]
    add x4, x4, x2
    br x4
fail:
    mov x0, #1
    b exit
success:
    mov x0, #0
exit:
    mov x8, #93
    svc #0
.balign 4
fn_offset:
    .reloc ., R_AARCH64_PLT32, success
    .word 0
got_offset:
    .reloc ., R_AARCH64_GOTPCREL32, value+4
    .word 0
.data
.globl value
value: .quad 99
