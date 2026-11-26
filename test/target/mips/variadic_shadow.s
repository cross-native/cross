# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Observe both copies of each argument and the independent count channel.
.set noreorder
.text
.globl observe_shadow
.ent observe_shadow
observe_shadow:
        mfc1 $2,$f12
        lui $8,0xc0e8
        xor $2,$2,$8
        xor $8,$4,$8
        or $2,$2,$8
        lui $8,0x1357
        ori $8,$8,0x9bdf
        xor $9,$5,$8
        or $2,$2,$9
        xor $8,$11,$8
        or $2,$2,$8
        xori $8,$3,2
        jr $31
        or $2,$2,$8
.end observe_shadow
