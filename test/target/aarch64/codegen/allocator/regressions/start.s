// Bare-metal startup for the allocator fuzzer on QEMU virt: maps the RAM as
// normal memory (../../bare.s), sets canaries in x19-x29, calls fz_run,
// checks the canaries and sp, prints fz_out as 16 hex digits per line, and
// exits through semihosting with 0, or with 128 plus the exception class of
// a fault.
	.section .text.start,"ax",@progbits
	.globl	_start
	.type	_start, %function
_start:
	adrp	x0, stack_top
	add	x0, x0, :lo12:stack_top
	mov	sp, x0
	movz	x0, #0x30, lsl #16
	msr	cpacr_el1, x0
	isb
	bl	map_normal_memory
	mov	x19, #0x1900
	mov	x20, #0x2000
	mov	x21, #0x2100
	mov	x22, #0x2200
	mov	x23, #0x2300
	mov	x24, #0x2400
	mov	x25, #0x2500
	mov	x26, #0x2600
	mov	x27, #0x2700
	mov	x28, #0x2800
	mov	x29, #0x2900
	movk	x19, #0x1919, lsl #48
	movk	x20, #0x2020, lsl #48
	movk	x28, #0x2828, lsl #48
	mov	x0, sp
	adrp	x1, saved_sp
	str	x0, [x1, :lo12:saved_sp]
	bl	fz_run
	adrp	x1, saved_sp
	ldr	x2, [x1, :lo12:saved_sp]
	mov	x3, sp
	mov	x4, #31
	cmp	x2, x3
	b.ne	bad
	mov	x4, #19
	mov	x2, #0x1900
	movk	x2, #0x1919, lsl #48
	cmp	x19, x2
	b.ne	bad
	mov	x4, #20
	mov	x2, #0x2000
	movk	x2, #0x2020, lsl #48
	cmp	x20, x2
	b.ne	bad
	mov	x4, #21
	mov	x2, #0x2100
	cmp	x21, x2
	b.ne	bad
	mov	x4, #22
	mov	x2, #0x2200
	cmp	x22, x2
	b.ne	bad
	mov	x4, #23
	mov	x2, #0x2300
	cmp	x23, x2
	b.ne	bad
	mov	x4, #24
	mov	x2, #0x2400
	cmp	x24, x2
	b.ne	bad
	mov	x4, #25
	mov	x2, #0x2500
	cmp	x25, x2
	b.ne	bad
	mov	x4, #26
	mov	x2, #0x2600
	cmp	x26, x2
	b.ne	bad
	mov	x4, #27
	mov	x2, #0x2700
	cmp	x27, x2
	b.ne	bad
	mov	x4, #28
	mov	x2, #0x2800
	movk	x2, #0x2828, lsl #48
	cmp	x28, x2
	b.ne	bad
	mov	x4, #29
	mov	x2, #0x2900
	cmp	x29, x2
	b.ne	bad
	// Print fz_count values of fz_out.
	adrp	x19, fz_out
	add	x19, x19, :lo12:fz_out
	adrp	x20, fz_count
	ldr	x20, [x20, :lo12:fz_count]
1:	cbz	x20, done
	ldr	x0, [x19], #8
	bl	print_hex
	sub	x20, x20, #1
	b	1b
bad:
	// "BAD" and the register number.
	movz	x1, #0x900, lsl #16
	mov	w3, #'B'
	strb	w3, [x1]
	mov	w3, #'A'
	strb	w3, [x1]
	mov	w3, #'D'
	strb	w3, [x1]
	mov	x0, x4
	bl	print_hex
done:
	mov	x0, #0
	b	semihost_exit

print_hex:
	movz	x1, #0x900, lsl #16
	mov	w2, #16
3:	lsr	x3, x0, #60
	cmp	w3, #10
	b.cc	4f
	add	w3, w3, #87
	b	5f
4:	add	w3, w3, #48
5:	strb	w3, [x1]
	lsl	x0, x0, #4
	subs	w2, w2, #1
	b.ne	3b
	mov	w3, #10
	strb	w3, [x1]
	ret

	.data
	.p2align	3
saved_sp:
	.xword	0

	.include "../../bare.s"
