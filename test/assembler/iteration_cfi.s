# SPDX-License-Identifier: GPL-3.0-or-later
.data
.irp outer,1,3 5
.irpc inner,"24"
.byte \outer,\inner
.endr
.endr
.irp n,7,8,9
.byte \n
.if \n == 8
.exitm
.endif
.endr
.text
.cfi_startproc
.cfi_personality 0x1b, personality
.cfi_lsda 0x1b, first_table
nop
.cfi_endproc
.cfi_startproc
.cfi_personality 0x1b, personality
.cfi_lsda 0x1b, second_table
nop
.cfi_endproc
.cfi_startproc
.cfi_personality 255
.cfi_lsda 255
nop
.cfi_endproc
