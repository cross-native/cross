# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

        .abicalls
        .text
        .set noreorder
before:
        la      $2,before
        la      $3,after
        la      $4,after+8
        la      $25,external
        la      $5,external-12($5)
        la      $6,after+0x12345($7)
        la      $8,external+0x10000
        la      $9,exported
        la      $10,weak_func
        jal     after
        nop
        jal     exported
        nop
        jal     nearby
        nop
nearby: nop
        .set reorder
        .align  4
after:  jr      $31
exported:
        nop
        .globl  exported
        .weak   weak_func
weak_func:
        nop
        la      $2,after+0x10000($1)
        la      $1,external+0x10000
