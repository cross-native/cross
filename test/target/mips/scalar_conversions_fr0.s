# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

# QEMU applies the MIPS64 FR=1 restriction to the legacy MIPS III CPU
# as well. Retry only the four paired conversions under FR=1, with the
# operands transported using the native FR=0 doubleword moves.
        .text
paired_conversion:
        daddiu $sp,$sp,-64
        sd $8,0($sp)
        sd $9,8($sp)
        sd $10,16($sp)
        sd $11,24($sp)
        sd $12,32($sp)
        sd $13,40($sp)
        sd $14,48($sp)
        sd $15,56($sp)
        mfc0 $12,$13
        andi $13,$12,0x7c
        addiu $15,$0,40             # Reserved instruction, outside a delay slot.
        bne $13,$15,unexpected_conversion_exception
        nop
        bltz $12,unexpected_conversion_exception
        nop
        mfc0 $8,$14
        nop
        lw $9,0($8)
        lui $12,0xffe0
        ori $12,$12,0x003f
        and $12,$12,$9
        lui $13,0x46a0
        ori $13,$13,0x0020
        beq $12,$13,conversion_input
        addiu $15,$0,0
        addiu $13,$13,1
        beq $12,$13,conversion_input
        addiu $15,$0,1
        lui $13,0x4620
        ori $13,$13,9
        beq $12,$13,conversion_input
        addiu $15,$0,2
        lui $13,0x4600
        ori $13,$13,9
        bne $12,$13,unexpected_conversion_exception
        addiu $15,$0,3

conversion_input:
        dmfc1 $11,$f0
        srl $12,$9,9
        andi $12,$12,0x78
        lui $13,%hi(read_pair)
        addiu $13,$13,%lo(read_pair)
        addu $13,$13,$12
        jr $13
        nop
read_pair:
        .irp f,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
        b conversion_operand
        dmfc1 $10,$f\f
        .endr

conversion_operand:
        mfc0 $14,$12
        lui $12,0x0400
        or $12,$12,$14
        mtc0 $12,$12
        nop
        nop
        nop

        addiu $12,$0,3
        beq $15,$12,truncate_single
        nop
        dmtc1 $10,$f0
        beq $15,$0,convert_single
        addiu $12,$0,1
        beq $15,$12,convert_double
        nop
        trunc.l.d $f0,$f0
        b conversion_result
        nop
truncate_single:
        mtc1 $10,$f0
        nop
        trunc.l.s $f0,$f0
        b conversion_result
        nop
convert_single:
        cvt.s.l $f0,$f0
        b conversion_result
        nop
convert_double:
        cvt.d.l $f0,$f0
conversion_result:
        dmfc1 $10,$f0
        mtc0 $14,$12
        nop
        nop
        nop
        dmtc1 $11,$f0
        srl $12,$9,4
        andi $12,$12,0x78
        lui $13,%hi(write_pair)
        addiu $13,$13,%lo(write_pair)
        bne $15,$0,conversion_store
        nop
        lui $13,%hi(write_single)
        addiu $13,$13,%lo(write_single)
conversion_store:
        addu $13,$13,$12
        jr $13
        nop
write_pair:
        .irp f,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
        b conversion_return
        dmtc1 $10,$f\f
        .endr
write_single:
        .irp f,0,2,4,6,8,10,12,14,16,18,20,22,24,26,28,30
        b conversion_return
        mtc1 $10,$f\f
        .endr

conversion_return:
        addiu $8,$8,4
        mtc0 $8,$14
        ld $8,0($sp)
        ld $9,8($sp)
        ld $10,16($sp)
        ld $11,24($sp)
        ld $12,32($sp)
        ld $13,40($sp)
        ld $14,48($sp)
        ld $15,56($sp)
        daddiu $sp,$sp,64
        eret
