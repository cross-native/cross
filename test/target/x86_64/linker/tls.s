# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    # Two 64-byte alignment units precede the thread pointer.
    lea thread+128(%rip),%rsi
    mov %rsi,(%rsi)
    mov $0x1002,%edi
    mov $158,%eax
    syscall
    test %eax,%eax
    jne .Lfail
    call dynamic_address
    lea thread(%rip),%r10
    cmp %rax,%r10
    jne .Lfail
    call local_address
    lea thread+64(%rip),%r10
    cmp %rax,%r10
    jne .Lfail
    mov initialized@gottpoff(%rip),%r11
    cmp $-128,%r11
    jne .Lfail
    mov %fs:0,%r12
    add initialized@gottpoff(%rip),%r12
    lea thread(%rip),%r10
    cmp %r12,%r10
    jne .Lfail
    movl $43,%fs:initialized@tpoff
    cmpl $43,(%r10)
    jne .Lfail
    xor %edi,%edi
    jmp .Lexit
.Lfail:
    mov $1,%edi
.Lexit:
    mov $60,%eax
    syscall
.section .tdata,"awT",@progbits
.globl initialized
.type initialized,@tls_object
initialized: .long 37
.size initialized,4
.bss
.p2align 6
thread: .skip 136
.section .note.GNU-stack,"",@progbits
