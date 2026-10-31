# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Prints P when test_entry returns zero. reverse is an eabi32 callee that
# reads its by-reference argument (a1) as it writes its result through the
# hidden pointer (a0): result.v[i] = source.v[15 - i] + i.
.set noreorder
.set noat
.section .text.boot,"ax",@progbits
.globl _start
_start:
    lui $sp,0x8080
    addiu $sp,$sp,-64
    lui $t0,%hi(seed)
    li $t1,1000
    sw $t1,%lo(seed)($t0)
    jal test_entry
    nop
    li $a0,70
    bne $v0,$zero,report
    nop
    li $a0,80
report:
    lui $t0,0xbf00
    ori $t0,$t0,0x0900
    sb $a0,0($t0)
    li $t1,10
    sb $t1,0($t0)
    move $a0,$zero
    li $v0,1
    li $t9,1
    .word 0x7000007f
halt:
    b halt
    nop
.text
.globl reverse
reverse:
    move $v0,$a0
    move $t0,$zero
1:
    li $t1,15
    subu $t1,$t1,$t0
    sll $t1,$t1,2
    addu $t1,$a1,$t1
    lw $t2,0($t1)
    nop
    addu $t2,$t2,$t0
    sll $t3,$t0,2
    addu $t3,$a0,$t3
    sw $t2,0($t3)
    addiu $t0,$t0,1
    slti $t4,$t0,16
    bne $t4,$zero,1b
    nop
    jr $ra
    nop
