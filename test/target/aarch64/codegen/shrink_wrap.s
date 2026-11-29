// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

.text
.globl test_main
.type test_main, %function
test_main:
    str x30, [sp, #-16]!
    mov x0, #0
    bl sw_early
    cmp x0, #7
    b.ne .Lfailure
    mov x0, #5
    bl sw_early
    cmp x0, #19
    b.ne .Lfailure
    mov x0, #0
    bl sw_select
    cmp x0, #8
    b.ne .Lfailure
    mov x0, #2
    bl sw_select
    cmp x0, #131
    b.ne .Lfailure
    mov x0, #0
    bl sw_loop
    cmp x0, #8
    b.ne .Lfailure
    mov x0, #3
    bl sw_loop
    cmp x0, #58
    b.ne .Lfailure
    mov w0, #0
    b .Lexit
.Lfailure:
    mov w0, #1
.Lexit:
    ldr x30, [sp], #16
    ret
.size test_main, .-test_main
