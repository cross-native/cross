// floating_abi_probe() under aapcs64: calls g_scale(3.0, 2.0f) under the
// "general-floats" model of floating_abi.xm with a canary in all 128 bits
// of v16, which that model preserves, and v_sub(10.0, 4.0, 0.5f) under
// "vector-floats"; returns 0, or the number of the failed check.
	.text
	.globl	floating_abi_probe
	.type	floating_abi_probe, %function
floating_abi_probe:
	stp	x29, x30, [sp, #-48]!
	mov	x29, sp
	str	d9, [sp, #16]
	adrp	x0, canary
	add	x0, x0, :lo12:canary
	ldr	q16, [x0]
	movz	x3, #0x4008, lsl #48
	movz	w4, #0x4000, lsl #16
	bl	g_scale
	mov	x0, #1
	movz	x1, #0x4018, lsl #48
	cmp	x6, x1
	b.ne	1f
	str	q16, [sp, #32]
	ldp	x1, x2, [sp, #32]
	adrp	x3, canary
	add	x3, x3, :lo12:canary
	ldp	x4, x5, [x3]
	mov	x0, #2
	cmp	x1, x4
	b.ne	1f
	mov	x0, #3
	cmp	x2, x5
	b.ne	1f
	fmov	d20, #10.0
	fmov	d21, #4.0
	fmov	s9, #0.5
	bl	v_sub
	mov	x0, #4
	fmov	d1, #8.0
	fcmp	d30, d1
	b.ne	1f
	mov	x0, #0
1:	ldr	d9, [sp, #16]
	ldp	x29, x30, [sp], #48
	ret

	.section .rodata
	.p2align	4
canary:
	.xword	0x1616161616161616, 0x6161616161616161
