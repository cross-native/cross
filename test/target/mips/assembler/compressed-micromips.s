# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

    .set noreorder
    .set micromips
    .text
    .globl compressed
    .type compressed,@function
compressed:
    addiusp -16
    sw $ra,12($sp)
    lui $2,%hi(value)
    lw $2,%lo(value)($2)
    jal add_five
    nop
    lw $ra,12($sp)
    jraddiusp 16
    .data
value:
    .word 32
