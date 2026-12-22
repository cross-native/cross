# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later

        .text
        .globl _start
_start:
        stwu %r1,-16(%r1)
        bl test
        li %r0,1
        sc
