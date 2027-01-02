# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Report P for a normal zero result, T for BREAK with the expected trace.
.set noreorder
.set noat
.section .text.boot,"ax",@progbits
.globl _start
_start:
        lui $sp,0x8080
        addiu $sp,$sp,-64
        lui $t0,%hi(trapped)
        addiu $t0,$t0,%lo(trapped)
        srl $t0,$t0,2
        lui $t1,0x03ff
        ori $t1,$t1,0xffff
        and $t0,$t0,$t1
        lui $t1,0x0800
        or $t0,$t0,$t1
        lui $t2,0x8000
        sw $t0,0x180($t2)
        sw $0,0x184($t2)
        mfc0 $t0,$12
        lui $t1,0xffbf
        ori $t1,$t1,0xfff8
        and $t0,$t0,$t1
        # A variadic function may save floating arguments.
        lui $t1,0x2000
        or $t0,$t0,$t1
        mtc0 $t0,$12
        nop
        nop
        move $s0,$sp
        jal test_entry
        nop
        bne $sp,$s0,fail
        nop
        bne $v0,$0,fail
        nop
        addiu $t1,$0,'P'
        b print
        nop
fail:
        addiu $t1,$0,'F'
print:
        lui $t0,0xbf00
        ori $t0,$t0,0x0900
        sb $t1,0($t0)
        addiu $t1,$0,10
        sb $t1,0($t0)
        move $a0,$0
        addiu $v0,$0,1
        addiu $25,$0,1
        .word 0x7000007f
halt:
        b halt
        nop
trapped:
        mfc0 $t0,$13
        andi $t0,$t0,0x7c
        addiu $t1,$0,36
        bne $t0,$t1,fail
        nop
        # The individual subscript cases link without trace variables.
        lui $t0,%hi(expected_trace)
        addiu $t0,$t0,%lo(expected_trace)
        beq $t0,$0,pass_trap
        nop
        lw $t1,0($t0)
        beq $t1,$0,fail
        nop
        lui $t0,%hi(bounds_trace)
        lw $t0,%lo(bounds_trace)($t0)
        bne $t0,$t1,fail
        nop
pass_trap:
        addiu $t1,$0,'T'
        b print
        nop
.weak expected_trace
.weak bounds_trace
