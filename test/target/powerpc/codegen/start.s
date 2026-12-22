# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

        .text
        .globl _start
_start:
        stwu %r1,-16(%r1)
        bl test
        li %r0,1
        sc

# Integer-only setjmp for the scheduling test. Save the caller's stack,
# link and nonvolatile GPRs so the second return takes the same path.
        .globl save_context
save_context:
        mflr %r0
        stw %r0,0(%r3)
        stw %r1,4(%r3)
        stmw %r14,8(%r3)
        li %r3,0
        blr

        .globl resume_context
resume_context:
        lwz %r0,0(%r3)
        mtlr %r0
        lwz %r1,4(%r3)
        lmw %r14,8(%r3)
        li %r3,1
        blr
