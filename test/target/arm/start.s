@ Copyright (C) 2026 Cross contributors
@ SPDX-License-Identifier: GPL-3.0-or-later
.syntax unified
.arm
.text
.global _start
_start:
    bl test_main
    mov r7,#1
    svc #0

.global save_context
save_context:
    stmia r0,{r4-r11,sp,lr}
    mov r0,#0
    bx lr

.global resume_context
resume_context:
    ldmia r0,{r4-r11,sp,lr}
    mov r0,#1
    bx lr
