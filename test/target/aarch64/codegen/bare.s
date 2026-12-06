// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Bare-metal support that the AArch64 startups for QEMU's virt machine
// include after their own code. map_normal_memory installs the vectors and
// maps the RAM as normal memory, so that unaligned accesses work as the
// default -mno-strict-align expects; it changes x0 and x1. A fault exits
// with 128 plus its exception class, and semihost_exit with the status in x0.
	.section .text.start,"ax",@progbits
	.type	map_normal_memory, %function
map_normal_memory:
	adrp	x0, vectors
	add	x0, x0, :lo12:vectors
	msr	vbar_el1, x0
	// Identity map of 1 GiB level-1 blocks: the peripherals below
	// 0x40000000 as Device-nGnRnE memory (attribute 0, never executed),
	// the RAM above as inner shareable normal memory (attribute 1).
	adrp	x1, translation_table
	add	x1, x1, :lo12:translation_table
	movz	x0, #0x0401
	movk	x0, #0x0060, lsl #48
	str	x0, [x1]
	movz	x0, #0x0705
	movk	x0, #0x4000, lsl #16
	str	x0, [x1, #8]
	msr	ttbr0_el1, x1
	// Attribute 0 Device-nGnRnE, attribute 1 write-back read/write-allocate.
	mov	x0, #0xff00
	msr	mair_el1, x0
	// 39-bit addresses from level 1, 4 KiB granule, write-back inner
	// shareable walks, no TTBR1 walks, 36-bit physical addresses.
	movz	x0, #0x3519
	movk	x0, #0x0080, lsl #16
	movk	x0, #0x0001, lsl #32
	msr	tcr_el1, x0
	dsb	ish
	isb
	tlbi	vmalle1
	dsb	ish
	isb
	// MMU, data and instruction caches on; alignment checks off.
	mrs	x0, sctlr_el1
	orr	x0, x0, #0x1
	orr	x0, x0, #0x4
	orr	x0, x0, #0x1000
	and	x0, x0, #0xfffffffffffffffd
	msr	sctlr_el1, x0
	isb
	ret
fault:
	mrs	x0, esr_el1
	lsr	x0, x0, #26
	add	x0, x0, #128
	// Semihosting SYS_EXIT with the status in x0, also for compiled code.
	.globl	semihost_exit
	.type	semihost_exit, %function
semihost_exit:
	adrp	x1, exit_block
	add	x1, x1, :lo12:exit_block
	str	x0, [x1, #8]
	mov	w0, #0x18
	hlt	#0xf000
1:	b	1b

	.balign	2048
vectors:
	.rept	16
	b	fault
	.balign	128
	.endr

	.data
	.p2align	3
exit_block:
	.xword	0x20026, 0

	.bss
	.balign	4096
translation_table:
	.space	4096
