// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Entry sp offsets: LIFO values at 0, 8 and 16, fixed input at 24, result at 32.
.text
.global foreign
.type foreign,%function
foreign:
    ldr w9,[sp]
    ldr x10,[sp,#8]
    ldr x11,[sp,#24]
    add x10,x10,x11
    add w9,w9,w11
    str x10,[sp,#8]
    str w9,[sp,#16]
    stp x10,x9,[sp,#32]
    ret
.global asm_call
.type asm_call,%function
asm_call:
    stp x29,x30,[sp,#-64]!
    mov x29,sp
    sub sp,sp,#48
    mov w9,#11
    str w9,[sp]
    mov x9,#5
    str x9,[sp,#8]
    mov x9,#17
    str x9,[sp,#24]
    bl managed
    ldp x9,x10,[sp,#32]
    ldr x11,[sp,#8]
    ldr w12,[sp,#16]
    cmp x9,#22
    b.ne .Lbad
    cmp x10,#28
    b.ne .Lbad
    cmp x11,#22
    b.ne .Lbad
    cmp w12,#28
    cset w0,ne
    b .Ldone
.Lbad:
    mov w0,#1
.Ldone:
    mov sp,x29
    ldp x29,x30,[sp],#64
    ret
