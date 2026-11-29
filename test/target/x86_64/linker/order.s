# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.section .text.caller,"ax",@progbits
.globl _start
.type _start,@function
_start:
    call active
    mov %eax,%edi
    mov $60,%eax
    syscall
.size _start,.-_start
.section .text.idle,"ax",@progbits
.type idle,@function
idle: ret
.size idle,.-idle
.section .text.active,"ax",@progbits
.globl active
.type active,@function
active: xor %eax,%eax
    ret
.size active,.-active
.section .rodata,"a",@progbits
.quad 17
.data
.quad active
.comm pending,8,8
.section .note.GNU-stack,"",@progbits
