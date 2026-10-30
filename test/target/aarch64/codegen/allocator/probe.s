// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl ra_tick
ra_tick:
    movz x1, #1
    movz x2, #2
    movz x3, #3
    movz x4, #4
    movz x5, #5
    movz x6, #6
    movz x7, #7
    movz x8, #8
    movz x9, #9
    movz x10, #10
    movz x11, #11
    movz x12, #12
    movz x13, #13
    movz x14, #14
    movz x15, #15
    movz x16, #16
    movz x17, #17
    movz x18, #18
    add w0, w0, w0, lsl #1
    add w0, w0, #7
    ret
.globl ra_pair
ra_pair:
    add w0, w1, w0, lsl #1
    ret
.globl ra_save_probe
ra_save_probe:
    stp x19, x20, [sp, #-32]!
    str x30, [sp, #16]
    movz x19, #0x1234
    movk x19, #0xabcd, lsl #48
    movz x20, #0x5678
    movk x20, #0xefab, lsl #48
    movz w0, #4
    bl ra_narrow
    movz w0, #0x1234
    cmp w19, w0
    b.ne 1f
    movz w0, #0x5678
    cmp w20, w0
    b.ne 1f
    movz w0, #0
    b 2f
1:
    movz w0, #1
2:
    ldr x30, [sp, #16]
    ldp x19, x20, [sp], #32
    ret

.globl ra_fp_tick
ra_fp_tick:
    fmov d8, x0
    fmov d9, x0
    fmov d10, x0
    fmov d11, x0
    fmov d12, x0
    fmov d13, x0
    fmov d14, x0
    fmov d15, x0
    ret
.globl ra_fp_probe
ra_fp_probe:
    stp x29, x30, [sp, #-80]!
    stp d8, d9, [sp, #16]
    stp d10, d11, [sp, #32]
    stp d12, d13, [sp, #48]
    stp d14, d15, [sp, #64]
    movz x9, #0x1234
    fmov d8, x9
    fmov d9, x9
    fmov d10, x9
    fmov d11, x9
    fmov d12, x9
    fmov d13, x9
    fmov d14, x9
    fmov d15, x9
    movz w0, #9
    bl ra_fp_bridge
    movz x9, #0x1234
    fmov x10, d8
    cmp x10, x9
    b.ne 1f
    fmov x10, d9
    cmp x10, x9
    b.ne 1f
    fmov x10, d10
    cmp x10, x9
    b.ne 1f
    fmov x10, d11
    cmp x10, x9
    b.ne 1f
    fmov x10, d12
    cmp x10, x9
    b.ne 1f
    fmov x10, d13
    cmp x10, x9
    b.ne 1f
    fmov x10, d14
    cmp x10, x9
    b.ne 1f
    fmov x10, d15
    cmp x10, x9
    b.ne 1f
    movz w0, #0
    b 2f
1:
    movz w0, #1
2:
    ldp d8, d9, [sp, #16]
    ldp d10, d11, [sp, #32]
    ldp d12, d13, [sp, #48]
    ldp d14, d15, [sp, #64]
    ldp x29, x30, [sp], #80
    ret
