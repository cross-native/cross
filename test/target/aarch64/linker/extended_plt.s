// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.global _start
_start:
 adr x0, dispatch
 ldrsw x1, [x0]
 add x0, x0, x1
 br x0
dispatch:
 .reloc ., R_AARCH64_PLT32, distant
 .word 0
.section .far,"ax"
.global distant
.type distant,%function
distant:
 mov x0,#0
 mov x8,#93
 svc #0
