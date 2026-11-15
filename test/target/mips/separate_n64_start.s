# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The n64 counterpart of separate_start.s: calls test_entry and prints P
# when it returns zero with a balanced stack, F otherwise, and T on any
# exception. separate_call(function, a, b, c) calls an n64 function with a
# canary in every register that n64 preserves, s0-s7, fp, and f24-f31, adds
# one to canary_failures when one comes back changed, and returns the
# function's result.
        .set noreorder
        .set noat
        .set mips64

        .macro LOAD64 reg, high, low
        lui \reg, ((\high) >> 16) & 0xffff
        ori \reg, \reg, (\high) & 0xffff
        dsll \reg, \reg, 16
        ori \reg, \reg, ((\low) >> 16) & 0xffff
        dsll \reg, \reg, 16
        ori \reg, \reg, (\low) & 0xffff
        .endm

        .macro CANARY reg, high, low
        LOAD64 $8, \high, \low
        bne \reg, $8, changed
        nop
        .endm

        .macro FCANARY reg, high, low
        dmfc1 $9, \reg
        LOAD64 $8, \high, \low
        bne $9, $8, changed
        nop
        .endm

        .macro FSET reg, high, low
        LOAD64 $8, \high, \low
        dmtc1 $8, \reg
        .endm

        .section .text.boot,"ax",@progbits
        .globl _start
_start:
        lui $29,0x8080
        daddiu $29,$29,-64
        # Route the general exception vector (BEV clear) to trap_handler.
        lui $8,%hi(trap_handler)
        daddiu $8,$8,%lo(trap_handler)
        srl $8,$8,2
        lui $9,0x03ff
        ori $9,$9,0xffff
        and $8,$8,$9
        lui $9,0x0800
        or $8,$8,$9
        lui $10,0x8000
        sw $8,0x180($10)
        sw $0,0x184($10)
        # Clear BEV, ERL, EXL, and IE; enable the 64-bit FPU (CU1 and FR).
        mfc0 $8,$12
        lui $9,0xffbf
        ori $9,$9,0xfff8
        and $8,$8,$9
        lui $9,0x2400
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
        daddiu $9,$0,'P'
        b print
        nop
fail:
        daddiu $9,$0,'F'
print:
        lui $8,0xbf00
        ori $8,$8,0x0900
        sb $9,0($8)
        daddiu $9,$0,10
        sb $9,0($8)
        move $4,$0
        daddiu $2,$0,1
        daddiu $25,$0,1
        # SDBBP 1, the Unified Hosting Interface trap.
        .word 0x7000007f
halt:
        b halt
        nop
trap_handler:
        daddiu $9,$0,'T'
        b print
        nop

        .globl separate_fatal
separate_fatal:
        b fail
        nop

        .globl separate_call
separate_call:
        daddiu $29,$29,-160
        sd $31,144($29)
        sd $16,0($29)
        sd $17,8($29)
        sd $18,16($29)
        sd $19,24($29)
        sd $20,32($29)
        sd $21,40($29)
        sd $22,48($29)
        sd $23,56($29)
        sd $30,64($29)
        sdc1 $f24,72($29)
        sdc1 $f25,80($29)
        sdc1 $f26,88($29)
        sdc1 $f27,96($29)
        sdc1 $f28,104($29)
        sdc1 $f29,112($29)
        sdc1 $f30,120($29)
        sdc1 $f31,128($29)
        move $25,$4
        move $4,$5
        move $5,$6
        move $6,$7
        LOAD64 $16, 0x13572468, 0x8a5a0110
        LOAD64 $17, 0x13572468, 0x8a5a0221
        LOAD64 $18, 0x13572468, 0x8a5a0332
        LOAD64 $19, 0x13572468, 0x8a5a0443
        LOAD64 $20, 0x13572468, 0x8a5a0554
        LOAD64 $21, 0x13572468, 0x8a5a0665
        LOAD64 $22, 0x13572468, 0x8a5a0776
        LOAD64 $23, 0x13572468, 0x8a5a0887
        LOAD64 $30, 0x13572468, 0x8a5a0998
        FSET $f24, 0x3ff02468, 0x8a5a0024
        FSET $f25, 0x3ff02468, 0x8a5a0025
        FSET $f26, 0x3ff02468, 0x8a5a0026
        FSET $f27, 0x3ff02468, 0x8a5a0027
        FSET $f28, 0x3ff02468, 0x8a5a0028
        FSET $f29, 0x3ff02468, 0x8a5a0029
        FSET $f30, 0x3ff02468, 0x8a5a0030
        FSET $f31, 0x3ff02468, 0x8a5a0031
        jalr $25
        nop
        CANARY $16, 0x13572468, 0x8a5a0110
        CANARY $17, 0x13572468, 0x8a5a0221
        CANARY $18, 0x13572468, 0x8a5a0332
        CANARY $19, 0x13572468, 0x8a5a0443
        CANARY $20, 0x13572468, 0x8a5a0554
        CANARY $21, 0x13572468, 0x8a5a0665
        CANARY $22, 0x13572468, 0x8a5a0776
        CANARY $23, 0x13572468, 0x8a5a0887
        CANARY $30, 0x13572468, 0x8a5a0998
        FCANARY $f24, 0x3ff02468, 0x8a5a0024
        FCANARY $f25, 0x3ff02468, 0x8a5a0025
        FCANARY $f26, 0x3ff02468, 0x8a5a0026
        FCANARY $f27, 0x3ff02468, 0x8a5a0027
        FCANARY $f28, 0x3ff02468, 0x8a5a0028
        FCANARY $f29, 0x3ff02468, 0x8a5a0029
        FCANARY $f30, 0x3ff02468, 0x8a5a0030
        FCANARY $f31, 0x3ff02468, 0x8a5a0031
        b checked
        nop
changed:
        lui $8,%hi(canary_failures)
        lw $9,%lo(canary_failures)($8)
        addiu $9,$9,1
        sw $9,%lo(canary_failures)($8)
checked:
        ld $16,0($29)
        ld $17,8($29)
        ld $18,16($29)
        ld $19,24($29)
        ld $20,32($29)
        ld $21,40($29)
        ld $22,48($29)
        ld $23,56($29)
        ld $30,64($29)
        ldc1 $f24,72($29)
        ldc1 $f25,80($29)
        ldc1 $f26,88($29)
        ldc1 $f27,96($29)
        ldc1 $f28,104($29)
        ldc1 $f29,112($29)
        ldc1 $f30,120($29)
        ldc1 $f31,128($29)
        ld $31,144($29)
        jr $31
        daddiu $29,$29,160
