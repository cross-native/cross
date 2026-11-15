# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# Calls test_entry and prints P when it returns zero with a balanced stack,
# F otherwise, and T on any exception. separate_call(function, a, b, c)
# calls an o32 function with a canary in every register that o32
# preserves, s0-s7, fp, and f20-f31, adds one to canary_failures when one
# comes back changed, and returns the function's result.
        .set noreorder
        .set noat
        .set mips3

        .macro LOAD32 reg, value
        lui \reg, ((\value) >> 16) & 0xffff
        ori \reg, \reg, (\value) & 0xffff
        .endm

        .macro CANARY reg, value
        LOAD32 $8, \value
        bne \reg, $8, changed
        nop
        .endm

        .macro FCANARY reg, value
        mfc1 $9, \reg
        nop
        LOAD32 $8, \value
        bne $9, $8, changed
        nop
        .endm

        .macro FSET reg, value
        LOAD32 $8, \value
        mtc1 $8, \reg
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
        # Clear BEV, ERL, EXL, and IE; enable the FPU.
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
        jal test_entry
        nop
        bne $29,$16,fail
        nop
        bne $2,$0,fail
        nop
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

        .globl separate_fatal
separate_fatal:
        b fail
        nop

        .globl separate_call
separate_call:
        addiu $29,$29,-112
        sw $31,104($29)
        sw $16,64($29)
        sw $17,68($29)
        sw $18,72($29)
        sw $19,76($29)
        sw $20,80($29)
        sw $21,84($29)
        sw $22,88($29)
        sw $23,92($29)
        sw $30,96($29)
        swc1 $f20,16($29)
        swc1 $f21,20($29)
        swc1 $f22,24($29)
        swc1 $f23,28($29)
        swc1 $f24,32($29)
        swc1 $f25,36($29)
        swc1 $f26,40($29)
        swc1 $f27,44($29)
        swc1 $f28,48($29)
        swc1 $f29,52($29)
        swc1 $f30,56($29)
        swc1 $f31,60($29)
        move $25,$4
        move $4,$5
        move $5,$6
        move $6,$7
        LOAD32 $16,0x8a5a0110
        LOAD32 $17,0x8a5a0221
        LOAD32 $18,0x8a5a0332
        LOAD32 $19,0x8a5a0443
        LOAD32 $20,0x8a5a0554
        LOAD32 $21,0x8a5a0665
        LOAD32 $22,0x8a5a0776
        LOAD32 $23,0x8a5a0887
        LOAD32 $30,0x8a5a0998
        FSET $f20,0x3f810020
        FSET $f21,0x3f810021
        FSET $f22,0x3f810022
        FSET $f23,0x3f810023
        FSET $f24,0x3f810024
        FSET $f25,0x3f810025
        FSET $f26,0x3f810026
        FSET $f27,0x3f810027
        FSET $f28,0x3f810028
        FSET $f29,0x3f810029
        FSET $f30,0x3f810030
        FSET $f31,0x3f810031
        jalr $25
        nop
        CANARY $16,0x8a5a0110
        CANARY $17,0x8a5a0221
        CANARY $18,0x8a5a0332
        CANARY $19,0x8a5a0443
        CANARY $20,0x8a5a0554
        CANARY $21,0x8a5a0665
        CANARY $22,0x8a5a0776
        CANARY $23,0x8a5a0887
        CANARY $30,0x8a5a0998
        FCANARY $f20,0x3f810020
        FCANARY $f21,0x3f810021
        FCANARY $f22,0x3f810022
        FCANARY $f23,0x3f810023
        FCANARY $f24,0x3f810024
        FCANARY $f25,0x3f810025
        FCANARY $f26,0x3f810026
        FCANARY $f27,0x3f810027
        FCANARY $f28,0x3f810028
        FCANARY $f29,0x3f810029
        FCANARY $f30,0x3f810030
        FCANARY $f31,0x3f810031
        b checked
        nop
changed:
        lui $8,%hi(canary_failures)
        lw $9,%lo(canary_failures)($8)
        nop
        addiu $9,$9,1
        sw $9,%lo(canary_failures)($8)
checked:
        lw $16,64($29)
        lw $17,68($29)
        lw $18,72($29)
        lw $19,76($29)
        lw $20,80($29)
        lw $21,84($29)
        lw $22,88($29)
        lw $23,92($29)
        lw $30,96($29)
        lwc1 $f20,16($29)
        lwc1 $f21,20($29)
        lwc1 $f22,24($29)
        lwc1 $f23,28($29)
        lwc1 $f24,32($29)
        lwc1 $f25,36($29)
        lwc1 $f26,40($29)
        lwc1 $f27,44($29)
        lwc1 $f28,48($29)
        lwc1 $f29,52($29)
        lwc1 $f30,56($29)
        lwc1 $f31,60($29)
        lw $31,104($29)
        nop
        jr $31
        addiu $29,$29,112
