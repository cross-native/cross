# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    xor %edi,%edi
    mov $60,%eax
    syscall
.section .note.GNU-stack,"",@progbits
.section .debug_info,"",@progbits
.balign 32
.rept 48
.ascii "debug record"
.quad _start+4
.endr
.fill 150000,1,42
