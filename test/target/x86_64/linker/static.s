# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
.type _start,@function
_start:
.cfi_startproc
    mov item@GOTPCREL(%rip),%r8
    lea item(%rip),%rax
    cmp %rax,%r8
    jne .Lfail
    cmp pointer(%rip),%rax
    jne .Lfail
    cmp $item,%rax
    jne .Lfail
    movl $item,%ecx
    cmp %ecx,%eax
    jne .Lfail
    call *function@GOTPCREL(%rip)
    cmp $19,%eax
    jne .Lfail
    call function@PLT
    cmp $19,%eax
    jne .Lfail
    call via_jump
    cmp $19,%eax
    jne .Lfail
    mov fallback@GOTPCREL(%rip),%rax
    test %rax,%rax
    jne .Lfail
    mov signed_slot(%rip),%rax
    cmp $-7,%rax
    jne .Lfail
    xor %edi,%edi
    jmp .Lexit
.Lfail:
    mov $1,%edi
.Lexit:
    mov $60,%eax
    syscall
.cfi_endproc
.size _start,.-_start
via_jump:
    jmp *function@GOTPCREL(%rip)
.weak fallback
.data
.p2align 3
pointer: .quad item
signed_slot: .quad -7
.section .note.GNU-stack,"",@progbits
