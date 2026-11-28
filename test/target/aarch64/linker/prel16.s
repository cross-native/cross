// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

.section .refs,"a",%progbits
.global refs
refs:
.hword far - .
.hword 0x1357
.hword far - refs
.hword 0x2468

.section .far,"a",%progbits
.global far
far:
.byte 0
