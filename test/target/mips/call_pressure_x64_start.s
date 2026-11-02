# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# The x64 counterpart of call_pressure_start.s for 32-bit addresses: the
# canaries in s1-s7 and fp are doublewords, all of which x64 preserves.
        .set noreorder
        .set noat
        .set mips3

        .macro LOAD64 reg, value
        lui \reg, 0x1357
        ori \reg, \reg, 0x2468
        dsll \reg, \reg, 16
        ori \reg, \reg, ((\value) >> 16) & 0xffff
        dsll \reg, \reg, 16
        ori \reg, \reg, (\value) & 0xffff
        .endm

        .macro CHECK reg, value
        LOAD64 $8, \value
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
        LOAD64 $17, 0x8a5a0221
        LOAD64 $18, 0x8a5a0332
        LOAD64 $19, 0x8a5a0443
        LOAD64 $20, 0x8a5a0554
        LOAD64 $21, 0x8a5a0665
        LOAD64 $22, 0x8a5a0776
        LOAD64 $23, 0x8a5a0887
        LOAD64 $30, 0x8a5a0998
        jal test_entry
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
