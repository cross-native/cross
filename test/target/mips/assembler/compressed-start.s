# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

    .set noreorder
    .text
    .globl _start
    .type _start,@function
_start:
    lui $sp,0x8080
    addiu $sp,$sp,-64
    jal compressed
    nop
    addiu $a0,$zero,1
    addiu $t0,$zero,37
    bne $v0,$t0,exit
    nop
    lui $t1,%hi(pointer)
    lw $t1,%lo(pointer)($t1)
    andi $t2,$t1,1
    beq $t2,$zero,exit
    nop
    jalr $t1
    nop
    addiu $a0,$v0,-37
exit:
    addiu $v0,$zero,1
    addiu $t9,$zero,1
    .word 0x7000007f
1:  b 1b
    nop
    .globl add_five
    .type add_five,@function
add_five:
    jr $ra
    addiu $v0,$v0,5
    .data
pointer:
    .word compressed
