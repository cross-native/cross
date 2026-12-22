# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# A static Linux program that exercises each relocation of the assembler and
# the linker. It writes "ok" and exits with 0, or with the number of the
# first check that fails.

	.text
	.globl	_start
_start:
	lis	%r13, _SDA_BASE_@ha
	addi	%r13, %r13, _SDA_BASE_@l
	lis	%r2, _SDA2_BASE_@ha
	addi	%r2, %r2, _SDA2_BASE_@l
	# The frame's back chain, and the return address in the caller's area.
	stwu	%r1, -32(%r1)

	li	%r31, 1			# absolute addresses in halves
	lis	%r3, words@ha
	lwz	%r4, words@l(%r3)
	addi	%r3, %r3, words@l
	lwz	%r5, 4(%r3)
	add	%r4, %r4, %r5
	cmpwi	%r4, 42
	bne-	fail
	lis	%r3, words@h
	ori	%r3, %r3, words@l
	lwzu	%r4, 4(%r3)
	cmpwi	%cr6, %r4, 12
	bne-	%cr6, fail

	li	%r31, 2			# small data through r13 and r2
	lwz	%r4, counter@sda21(%r13)
	addi	%r4, %r4, 5
	stw	%r4, zeroed@sda21(%r13)
	lwz	%r5, zeroed@sdarel(%r13)
	lwz	%r6, constant@sda21(%r2)
	add	%r5, %r5, %r6
	cmpwi	%r5, 1112
	bne-	fail
	la	%r7, counter@sda21(%r13)
	lwz	%r4, 4(%r7)
	cmplwi	%r4, 0xbeef
	bne-	fail

	li	%r31, 3			# a call, and a loop on the counter
	li	%r3, 10
	bl	triangle
	cmpwi	%r3, 55
	bne-	fail

	li	%r31, 4			# a jump through a table of addresses
	lis	%r3, table@ha
	addi	%r3, %r3, table@l
	li	%r4, 2
	slwi	%r4, %r4, 2
	lwzx	%r4, %r3, %r4
	mtctr	%r4
	bctr
case0:	b	fail
case1:	b	fail
case2:
	li	%r31, 5			# a table of distances
	lis	%r3, distances@ha
	addi	%r3, %r3, distances@l
	lwz	%r4, 0(%r3)
	add	%r4, %r4, %r3
	mtlr	%r4
	blrl
	cmpwi	%r3, 77
	bne-	fail

	li	%r31, 6			# floating point
	lfd	%f1, half@sda21(%r2)
	lis	%r3, three@ha
	lfs	%f2, three@l(%r3)
	fmadd	%f3, %f1, %f2, %f1
	fctiwz	%f3, %f3
	stfd	%f3, 16(%r1)
	lwz	%r4, 20(%r1)
	cmpwi	%r4, 2
	bne-	fail

	li	%r31, 7			# a pair of words through the carry
	li	%r5, -1
	li	%r6, 1
	addc	%r7, %r5, %r6
	addze	%r8, %r6
	cmpwi	%r7, 0
	cmpwi	%cr1, %r8, 2
	crand	eq, eq, 4*cr1+eq
	bne-	fail

	li	%r31, 8			# a reservation
	lis	%r3, words@ha
	addi	%r3, %r3, words@l
1:	lwarx	%r4, 0, %r3
	addi	%r4, %r4, 1
	stwcx.	%r4, 0, %r3
	bne-	1b
	lhz	%r4, 2(%r3)
	cmpwi	%r4, 31
	bne-	fail

	li	%r31, 9			# calls that Linux compilers mark for a table
	li	%r3, 4
	.reloc	., R_PPC_PLTREL24, triangle
	bl	.
	.reloc	., R_PPC_LOCAL24PC, triangle
	bl	.
	cmpwi	%r3, 55
	bne-	fail

	li	%r0, 4			# write
	li	%r3, 1
	lis	%r4, message@ha
	addi	%r4, %r4, message@l
	li	%r5, 3
	sc
	li	%r31, 0
fail:
	li	%r0, 1			# exit
	mr	%r3, %r31
	sc

	.section .text.triangle, "ax"
triangle:
	mflr	%r0
	stw	%r0, 4(%r1)
	stwu	%r1, -16(%r1)
	mtctr	%r3
	li	%r4, 0
0:	mfctr	%r5
	add	%r4, %r4, %r5
	bdnz+	0b
	mr	%r3, %r4
	lwz	%r0, 20(%r1)
	addi	%r1, %r1, 16
	mtlr	%r0
	blr

	.section .text.far, "ax"
far:	li	%r3, 77
	blr

	.data
words:	.long	30, 12
table:	.long	case0, case1, case2
	.section .rodata
	.balign	4
distances:
	.long	far - .
three:	.float	3.0
message:
	.ascii	"ok\n"
	.section .sdata, "aw"
counter:
	.long	95, 0xbeef
	.section .sbss, "aw", @nobits
zeroed:	.space	4
	.section .sdata2, "a"
	.balign	8
half:	.double	0.5
constant:
	.long	1012
