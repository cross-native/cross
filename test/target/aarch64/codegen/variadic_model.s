// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
    .text
    .globl counted_probe
    .type counted_probe, %function
counted_probe:
    cmp w8, w0
    b.ne 1f
    cmp x9, x0
    b.ne 1f
    cmp w8, #1
    b.eq 2f
    cmp x10, x1
    b.ne 1f
    cmp x11, x2
    b.ne 1f
2:
    mov w0, #0
    ret
1:
    mov w0, #1
    ret
    .size counted_probe, .-counted_probe
