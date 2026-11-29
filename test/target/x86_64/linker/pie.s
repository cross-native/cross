# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    # Find AT_PHDR and AT_PHNUM on the initial Linux stack.
    mov (%rsp),%rcx
    lea 16(%rsp,%rcx,8),%rsi
.Lenv:
    lodsq
    test %rax,%rax
    jne .Lenv
    xor %ebx,%ebx
    xor %ecx,%ecx
.Laux:
    lodsq
    test %rax,%rax
    je .Lphdr
    mov (%rsi),%rdx
    cmp $3,%rax
    cmove %rdx,%rbx
    cmp $5,%rax
    cmove %rdx,%rcx
    add $8,%rsi
    jmp .Laux
.Lphdr:
    lea _DYNAMIC(%rip),%rsi
.Lfind:
    test %rcx,%rcx
    je .Lfail
    cmpl $2,(%rbx)
    je .Ldynamic
    add $56,%rbx
    dec %rcx
    jmp .Lfind
.Ldynamic:
    mov %rsi,%r8
    sub 16(%rbx),%r8
    xor %ebx,%ebx
    xor %ecx,%ecx
.Ltag:
    lodsq
    test %rax,%rax
    je .Lrelocate
    mov (%rsi),%rdx
    cmp $7,%rax
    cmove %rdx,%rbx
    cmp $8,%rax
    cmove %rdx,%rcx
    add $8,%rsi
    jmp .Ltag
.Lrelocate:
    cmp $48,%rcx
    jne .Lfail
    add %r8,%rbx
.Lrela:
    cmpq $8,8(%rbx)
    jne .Lfail
    mov (%rbx),%rdi
    mov 16(%rbx),%rax
    add %r8,%rax
    mov %rax,(%rdi,%r8)
    add $24,%rbx
    sub $24,%rcx
    jne .Lrela
    lea item(%rip),%rax
    lea item@GOTPCREL(%rip),%rsi
    cmp (%rsi),%rax
    jne .Lfail
    add $3,%rax
    cmp pointer(%rip),%rax
    jne .Lfail
    cmpq $0,weak_ptr(%rip)
    jne .Lfail
    xor %edi,%edi
    jmp .Lexit
.Lfail:
    mov $1,%edi
.Lexit:
    mov $60,%eax
    syscall
.data
.p2align 3
.globl item
item: .quad 11
pointer: .quad item+3
.weak missing
weak_ptr: .quad missing
.section .note.GNU-stack,"",@progbits
