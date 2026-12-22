# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
        .text
        .globl _start
_start:
        lis     %r1,0x8180
        addi    %r1,%r1,-32
        lis     %r13,_SDA_BASE_@ha
        addi    %r13,%r13,_SDA_BASE_@l
        lis     %r2,_SDA2_BASE_@ha
        addi    %r2,%r2,_SDA2_BASE_@l
        mfspr   %r3,920
        oris    %r3,%r3,0xa000
        mtspr   920,%r3
        isync
        li      %r0,0
        mtspr   912,%r0
        lis     %r3,0x0206
        ori     %r3,%r3,0x0206
        mtspr   913,%r3
        lis     %r3,4
        addi    %r3,%r3,4
        mtspr   914,%r3
        lis     %r3,5
        addi    %r3,%r3,5
        mtspr   915,%r3
        lis     %r3,6
        addi    %r3,%r3,6
        mtspr   916,%r3
        lis     %r3,7
        addi    %r3,%r3,7
        mtspr   917,%r3
        mtspr   918,%r0
        mtspr   919,%r0
        mtfsb1  29
        # Dirty both ends first: the loader may already have cleared them.
        lis     %r3,__bss_start@ha
        addi    %r3,%r3,__bss_start@l
        lis     %r4,_end@ha
        addi    %r4,%r4,_end@l
        stw     %r3,0(%r3)
        stw     %r4,-4(%r4)
1:      stw     %r0,0(%r3)
        addi    %r3,%r3,4
        cmplw   %r3,%r4
        blt     1b
        bl      run
        cmpwi   %r3,0
        lis     %r3,0x4241
        ori     %r3,%r3,0x440d         # BAD
        bne     2f
        lis     %r3,0x4f4b
        ori     %r3,%r3,0x0d00         # OK
2:      bl      word
        lis     %r3,0x444f
        ori     %r3,%r3,0x4e45         # DONE
        bl      word
        lis     %r3,0x0d00
        bl      word
3:      b       3b

# EXI channel 0, device 1: select, issue the UART write command, send r3.
word:   lis     %r6,0xcc00
        ori     %r6,%r6,0x6800
        li      %r7,0x130
        stw     %r7,0(%r6)
        lis     %r8,0xa001
        li      %r7,0x35
        li      %r9,2
        mtctr   %r9
4:      stw     %r8,16(%r6)
        stw     %r7,12(%r6)
5:      lwz     %r8,12(%r6)
        andi.   %r8,%r8,1
        bne     5b
        mr      %r8,%r3
        bdnz    4b
        li      %r7,0
        stw     %r7,0(%r6)
        blr
