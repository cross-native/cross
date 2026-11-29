# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.abicalls
.set noreorder
.text
    addiu $4, $28, %tlsldm(orange)
    lw $5, %gottprel(local_b)($28)
    addiu $6, $28, %tlsgd(orange)
    lw $7, %gottprel(green)($28)
.section .tdata,"awT",@progbits
local_b: .word 0
