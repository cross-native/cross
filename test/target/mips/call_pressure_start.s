# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Calls test_entry with a canary in s1-s7 and fp and the stack pointer in
# s0, and prints P when it returns zero with every canary and the stack
# intact, F otherwise, and T on any exception. The canaries are sign-extended
# words, all that a callee saving words preserves on a 64-bit CPU.
        .set noreorder
        .set noat
        .set mips3

        .macro LOAD32 reg, value
        lui \reg, ((\value) >> 16) & 0xffff
        ori \reg, \reg, (\value) & 0xffff
        .endm

        .macro CHECK reg, value
        LOAD32 $8, \value
        bne \reg, $8, fail
        nop
        .endm

        .section .text.boot,"ax",@progbits
        .globl _start
_start:
        lui $29,0x8080
        addiu $29,$29,-64
        # Route the general exception vector (BEV clear) to trap_handler.
        lui $8,%hi(trap_handler)
        addiu $8,$8,%lo(trap_handler)
        srl $8,$8,2
        lui $9,0x03ff
        ori $9,$9,0xffff
        and $8,$8,$9
        lui $9,0x0800
        or $8,$8,$9
        lui $10,0x8000
        sw $8,0x180($10)
        sw $0,0x184($10)
        # Clear BEV, ERL, EXL, and IE; enable the FPU for floating code.
        mfc0 $8,$12
        lui $9,0xffbf
        ori $9,$9,0xfff8
        and $8,$8,$9
        lui $9,0x2000
        or $8,$8,$9
        mtc0 $8,$12
        nop
        nop
        move $16,$29
        LOAD32 $17, 0x8a5a0221
        LOAD32 $18, 0x8a5a0332
        LOAD32 $19, 0x8a5a0443
        LOAD32 $20, 0x8a5a0554
        LOAD32 $21, 0x8a5a0665
        LOAD32 $22, 0x8a5a0776
        LOAD32 $23, 0x8a5a0887
        LOAD32 $30, 0x8a5a0998
        # o32 PIC entry points use their own address to establish $gp.
        lui $25,%hi(test_entry)
        addiu $25,$25,%lo(test_entry)
        jalr $25
        nop
        bne $29,$16,fail
        nop
        bne $2,$0,fail
        nop
        CHECK $17, 0x8a5a0221
        CHECK $18, 0x8a5a0332
        CHECK $19, 0x8a5a0443
        CHECK $20, 0x8a5a0554
        CHECK $21, 0x8a5a0665
        CHECK $22, 0x8a5a0776
        CHECK $23, 0x8a5a0887
        CHECK $30, 0x8a5a0998
        addiu $9,$0,'P'
        b print
        nop
fail:
        addiu $9,$0,'F'
print:
        lui $8,0xbf00
        ori $8,$8,0x0900
        sb $9,0($8)
        addiu $9,$0,10
        sb $9,0($8)
        move $4,$0
        addiu $2,$0,1
        addiu $25,$0,1
        .word 0x7000007f
halt:
        b halt
        nop
trap_handler:
        addiu $9,$0,'T'
        b print
        nop
