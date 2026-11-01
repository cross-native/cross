// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later

// Startup at EL1 on QEMU's virt machine: maps the RAM as normal memory, so
// that unaligned and vector accesses work, starts the PMU cycle counter, and
// exits through semihosting with benchmark_main's result, or with 128 plus
// the exception class of a fault.

        .section .text.boot,"ax",%progbits
        .globl  _start
        .type   _start, %function
_start:
        adrp    x0, stack_top
        add     x0, x0, :lo12:stack_top
        mov     sp, x0
        adrp    x0, vectors
        add     x0, x0, :lo12:vectors
        msr     vbar_el1, x0
        // Floating-point and Advanced SIMD instructions do not trap.
        mov     x0, #(3 << 20)
        msr     cpacr_el1, x0

        // Identity map of 1 GiB level-1 blocks: the peripherals below
        // 0x40000000 as Device-nGnRnE memory (attribute 0, never executed),
        // the RAM above as inner shareable normal memory (attribute 1).
        adrp    x1, translation_table
        add     x1, x1, :lo12:translation_table
        movz    x0, #0x0401
        movk    x0, #0x0060, lsl #48
        str     x0, [x1]
        movz    x0, #0x0705
        movk    x0, #0x4000, lsl #16
        str     x0, [x1, #8]
        msr     ttbr0_el1, x1
        // Attribute 0 Device-nGnRnE, attribute 1 write-back read/write-allocate.
        mov     x0, #0xff00
        msr     mair_el1, x0
        // 39-bit addresses from level 1, 4 KiB granule, write-back inner
        // shareable walks, no TTBR1 walks, 36-bit physical addresses.
        movz    x0, #0x3519
        movk    x0, #0x0080, lsl #16
        movk    x0, #0x0001, lsl #32
        msr     tcr_el1, x0
        dsb     ish
        isb
        tlbi    vmalle1
        dsb     ish
        isb
        // MMU, data and instruction caches on; alignment checks off.
        mrs     x0, sctlr_el1
        orr     x0, x0, #(1 << 0)
        orr     x0, x0, #(1 << 2)
        orr     x0, x0, #(1 << 12)
        bic     x0, x0, #(1 << 1)
        msr     sctlr_el1, x0
        isb

        // PMCCNTR_EL0 counts every cycle at EL0 and EL1.
        msr     pmccfiltr_el0, xzr
        mov     x0, #1
        msr     pmcr_el0, x0
        mov     x0, #(1 << 31)
        msr     pmcntenset_el0, x0
        isb

        bl      benchmark_main
        mov     w0, w0
        b       exit
fault:
        mrs     x0, esr_el1
        lsr     x0, x0, #26
        add     x0, x0, #128
exit:
        // SYS_EXIT with ADP_Stopped_ApplicationExit and the status in x0.
        adrp    x1, exit_block
        add     x1, x1, :lo12:exit_block
        str     x0, [x1, #8]
        mov     w0, #0x18
        hlt     #0xf000
1:      b       1b

        .balign 2048
vectors:
        .rept   16
        b       fault
        .balign 128
        .endr

        .data
        .balign 8
exit_block:
        .xword  0x20026, 0

        .bss
        .balign 4096
translation_table:
        .space  4096
