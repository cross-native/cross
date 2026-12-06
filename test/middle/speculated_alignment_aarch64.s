// Copyright (C) 2026 Cross contributors
// SPDX-License-Identifier: GPL-3.0-or-later
//
// test_main for the AArch64 runtime harness: turns alignment checks on
// (SCTLR_EL1.A), so that a misaligned load faults, and returns the result
// of test_entry.
	.text
	.globl	test_main
	.type	test_main, %function
test_main:
	mrs	x0, sctlr_el1
	orr	x0, x0, #0x2
	msr	sctlr_el1, x0
	isb
	b	test_entry
