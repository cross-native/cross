# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
# Linux AArch64. Load two independent instances from a validated NRO.
        .text
        .global _start
_start:
        adr     x20, file
        mov     x0, #0x10000000
        bl      load
        mov     x0, #0x1700000000
        bl      load
        mov     w0, #0
        b       exit
fail:   mov     w0, #1
exit:   mov     x8, #93
        svc     #0

load:   mov     x21, x30
        mov     x19, x0
        ldr     w22, [x20, #0x18]
        ldr     w1, [x20, #0x38]
        add     x1, x1, x22
        mov     x2, #3
        mov     x3, #34
        mov     x4, #-1
        mov     x5, #0
        mov     x8, #222
        svc     #0
        cmp     x0, x19
        b.ne    fail
        mov     x9, #0
copy:   ldr     x10, [x20, x9]
        str     x10, [x19, x9]
        add     x9, x9, #8
        cmp     x9, x22
        b.ne    copy

        ldr     w9, [x19, #4]
        add     x9, x19, x9
        ldrsw   x10, [x9, #4]
        add     x9, x9, x10
        mov     x12, #0
        mov     x13, #0
tag:    ldp     x10, x11, [x9], #16
        cmp     x10, #7
        csel    x12, x11, x12, eq
        cmp     x10, #8
        csel    x13, x11, x13, eq
        cbnz    x10, tag
        cbz     x12, fail
        cbz     x13, fail
        add     x12, x19, x12
rela:   ldp     x9, x10, [x12]
        cmp     x10, #1027
        b.ne    fail
        ldr     x11, [x12, #16]
        add     x11, x11, x19
        str     x11, [x19, x9]
        add     x12, x12, #24
        subs    x13, x13, #24
        b.ne    rela

        mov     x0, x19
        ldr     w1, [x19, #0x24]
        mov     x2, #5
        mov     x8, #226
        svc     #0
        cbnz    x0, fail
        ldp     w0, w1, [x19, #0x28]
        add     x0, x0, x19
        mov     x2, #1
        mov     x8, #226
        svc     #0
        cbnz    x0, fail
        blr     x19
        ldr     w1, expected
        cmp     w0, w1
        b.ne    fail
        ret     x21
expected:
        .word   RESULT
        .balign 8
file:   .incbin "app.nro"
