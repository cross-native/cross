# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
    .set noreorder

    .macro body section, name, bytes
    .section \section,"ax",@progbits
    .align 5
    .globl \name
    .type \name,@function
\name:
    .space \bytes
    .size \name, .-\name
    .endm

    .section .text.depth.root,"ax",@progbits
    .align 5
    .globl root
    .type root,@function
root:
    jal middle
    nop
    .space 152
    .size root, .-root
    body .text.depth.middle, middle, 64
    body .text.depth.bystander, bystander, 32
    body .text.depth.leaf, leaf, 64
    body .text.depth.space1, depth_space1, 32
    body .text.depth.space2, depth_space2, 32
    body .text.depth.space3, depth_space3, 32
    body .text.depth.space4, depth_space4, 32
    body .text.depth.space5, depth_space5, 32
    body .text.depth.space6, depth_space6, 32
    body .text.depth.space7, depth_space7, 32

    body .text.shift.first, first, 32
    body .text.shift.second, second, 128
    body .text.shift.space1, shift_space1, 32
    body .text.shift.space2, shift_space2, 32
    body .text.shift.space3, shift_space3, 32
    body .text.shift.space4, shift_space4, 32
    body .outside, outside, 32
