# SPDX-License-Identifier: GPL-3.0-or-later
.gnu_attribute Tag_GNU_MIPS_ABI_FP, 1
.gnu_attribute Tag_GNU_MIPS_ABI_MSA, 1
.gnu_attribute 32, 1, "gnu"
.set noreorder
.text
.insn
li $2, %lo(item)
li $3, item
la $4, item
la $5, item+8($7)
lw $4, item
sw $4, item+8($4)
ld $4, 0($4)
sd $6, 32766($5)
ld $6, item
ld $6, item+32765
div $4, $5
divu $4, $5, $6
rem $5, $6, -1
remu $2, $3, 7
la $2, local_word+4
lw $3, local_word
.sdata
local_word: .word 12
.text
.set nomacro
lw $3, local_word
la $5, later_word
.sdata
later_word: .word 5
