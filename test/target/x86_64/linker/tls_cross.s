# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl _start
_start:
    lea tcb(%rip),%rsi
    mov %rsi,(%rsi)
    mov $158,%eax
    mov $0x1002,%edi
    syscall
    test %eax,%eax
    jne .Lfail
    call tls_address_entry
    lea block(%rip),%rcx
    cmp %rcx,%rax
    jne .Lfail
    movq $5,(%rax)
    movq $12,%fs:external_tls@tpoff
    call tls_models_entry
    cmp $18,%rax
    jne .Lfail
    xor %edi,%edi
    jmp .Lexit
.Lfail:
    mov $1,%edi
.Lexit:
    mov $60,%eax
    syscall
.section .tbss,"awT",@nobits
.p2align 3
.globl external_tls
.type external_tls,@tls_object
external_tls: .skip 8
.bss
.p2align 3
block: .skip 16
tcb: .skip 8
.section .note.GNU-stack,"",@progbits
