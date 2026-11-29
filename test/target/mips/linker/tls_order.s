# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.abicalls
.set noreorder
.text
.globl _start
_start:
    lw $2, %gottprel(green)($28)
    lw $3, %gottprel(orange)($28)
    addiu $4, $28, %tlsgd(local_a)
    lw $5, %gottprel(local_b)($28)
    addiu $6, $28, %tlsldm(green)
    addiu $7, $28, %tlsgd(green)
    lw $8, %got(object)($28)
    lw $9, %gottprel(alias)($28)
    lw $2, %gottprel(green)($28)
.section .tdata,"awT",@progbits
.globl green, orange, alias
green:
alias: .word 0
orange: .word 0
local_a: .word 0
local_b: .word 0
.data
.globl object
object: .word 0
