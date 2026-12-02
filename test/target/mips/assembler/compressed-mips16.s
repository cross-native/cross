# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

    .set noreorder
    .set mips16
    .text
    .globl compressed
    .type compressed,@function
compressed:
    save $ra,16
    la $2,value
    lw $2,0($2)
    jal add_five
    nop
    restore $ra,16
    jr $ra
    nop
    .p2align 2
value:
    .word 32
