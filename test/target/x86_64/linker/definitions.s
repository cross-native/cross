# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
.text
.globl function
.type function,@function
function:
.cfi_startproc
    mov $19,%eax
    ret
.cfi_endproc
.size function,.-function
.data
.globl item
.type item,@object
item: .quad 23
.size item,.-item
.section .init_array.200,"aw",@init_array
.quad _start
.section .init_array.9,"aw",@init_array
.quad function
.section .fini_array,"aw",@fini_array
.quad function
.section .note.GNU-stack,"",@progbits
