# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# An x64 bridge must preserve the full canary even though its o32 callee
# restores s0 with lw, destroying the incoming high word.
.set noreorder
.set noat
.set mips3
.section .text.boot,"ax",@progbits
.globl _start
_start:
    lui $sp,0x8080
    addiu $sp,$sp,-64
    lui $s0,0x1234
    ori $s0,$s0,0x5678
    dsll32 $s0,$s0,0
    lui $t0,0x2345
    ori $t0,$t0,0x6789
    or $s0,$s0,$t0
    lui $a0,%hi(foreign)
    addiu $a0,$a0,%lo(foreign)
    li $a1,42
    jal bridge
    nop
    li $t0,43
    bne $v0,$t0,result_fail
    nop
    lui $t0,0x1234
    ori $t0,$t0,0x5678
    dsll32 $t0,$t0,0
    lui $t1,0x2345
    ori $t1,$t1,0x6789
    or $t0,$t0,$t1
    li $a0,70
    bne $s0,$t0,report
    nop
    li $a0,80
    b report
    nop
result_fail:
    li $a0,82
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
.globl foreign
foreign:
    addiu $sp,$sp,-8
    sw $s0,0($sp)
    li $s0,99
    move $v0,$a0
    lw $s0,0($sp)
    jr $ra
    addiu $sp,$sp,8
