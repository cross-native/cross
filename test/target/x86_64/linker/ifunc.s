// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start, choose
.type choose, @gnu_indirect_function
choose:
    lea implementation(%rip), %rax
    ret
implementation:
    mov $47, %eax
    ret

_start:
    lea __rela_iplt_start(%rip), %r12
    lea __rela_iplt_end(%rip), %r13
next:
    cmp %r13, %r12
    je ready
    cmpq $37, 8(%r12)
    jne fail
    call *16(%r12)
    mov (%r12), %rdx
    mov %rax, (%rdx)
    add $24, %r12
    jmp next
ready:
    call choose
    cmp $47, %eax
    jne fail
    call *choose@GOTPCREL(%rip)
    cmp $47, %eax
    jne fail
    call *saved(%rip)
    cmp $47, %eax
    jne fail
    xor %edi, %edi
    jmp exit
fail:
    mov $1, %edi
exit:
    mov $60, %eax
    syscall
.data
saved: .quad choose
.section .note.GNU-stack,"",@progbits
