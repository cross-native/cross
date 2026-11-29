// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
.text
.global _start
_start:
        adrp x0, :tlsgd:source
        add x0, x0, :tlsgd_lo12:source
        bl __tls_get_addr
        nop
        adr x0, :tlsgd:source
        bl __tls_get_addr
        nop
        movz x0, #:tlsgd_g1:source
        movk x0, #:tlsgd_g0_nc:source
        add x0, x4, x0
        bl __tls_get_addr
        nop
        adrp x0, :tlsdesc:source
        ldr x1, [x0, :tlsdesc_lo12:source]
        add x0, x0, :tlsdesc_lo12:source
        .tlsdesccall source
        blr x1
        ldr x1, :tlsdesc:source
        adr x0, :tlsdesc:source
        .tlsdesccall source
        blr x1
        movz x2, #:tlsdesc_off_g1:source
        movk x2, #:tlsdesc_off_g0_nc:source
        .tlsdescldr source
        ldr x1, [x4, x2]
        .tlsdescadd source
        add x0, x4, x2
        .tlsdesccall source
        blr x1
        adr x0, :tlsldm:source
        bl __tls_get_addr
        adrp x0, :tlsldm:source
        add x0, x0, :tlsldm_lo12_nc:source
        bl __tls_get_addr
        add x0, x0, :dtprel_hi12:source
        add x0, x0, :dtprel_lo12_nc:source
        ldr x1, [x0, :dtprel_lo12_nc:source]
        movz x1, #:dtprel_g1:source
        movk x1, #:dtprel_g0_nc:source
        ret
.section .tbss,"awT",%nobits
.balign 16
.space 0x12340
source: .space 8
