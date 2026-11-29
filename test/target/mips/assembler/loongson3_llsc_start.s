# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

        .include "../../../support/mips_entry_start.s"

        .text
        .set noreorder
        .globl change_word
change_word:
        addiu $5,$0,2
1:      addiu $5,$5,-1
        ll $2,0($4)
        bnez $5,1b
        nop
        addiu $2,$2,7
        sc $2,0($4)
        jr $31
        nop
