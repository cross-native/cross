// One statement per form of the shipped AArch64 instruction table,
// each selecting that form; the comment names the entry.
	add x1, x2, #4095 // add/x-immediate
	add w1, w2, #4095 // add/w-immediate
	add x1, x2, #-4096 // add/x-negative
	add w1, w2, #-4096 // add/w-negative
	add x3, x4, x5, asr #63 // add/x-shifted
	add w3, w4, w5, asr #31 // add/w-shifted
	add x6, sp, w7, sxth #2 // add/x-extended-w
	add x8, x9, x10, sxtx #4 // add/x-extended-x
	add sp, x11, x12 // add/x-sp
	add w13, w14, w15, uxtb #1 // add/w-extended
	add wsp, w16, w17 // add/w-sp
	adds x1, x2, #4095 // adds/x-immediate
	adds w1, w2, #4095 // adds/w-immediate
	adds x1, x2, #-4096 // adds/x-negative
	adds w1, w2, #-4096 // adds/w-negative
	adds x3, x4, x5, asr #63 // adds/x-shifted
	adds w3, w4, w5, asr #31 // adds/w-shifted
	adds x6, sp, w7, sxth #2 // adds/x-extended-w
	adds x8, x9, x10, sxtx #4 // adds/x-extended-x
	adds x11, sp, x12 // adds/x-sp
	adds w13, w14, w15, uxtb #1 // adds/w-extended
	adds w16, wsp, w17 // adds/w-sp
	sub x1, x2, #4095 // sub/x-immediate
	sub w1, w2, #4095 // sub/w-immediate
	sub x1, x2, #-4096 // sub/x-negative
	sub w1, w2, #-4096 // sub/w-negative
	sub x3, x4, x5, asr #63 // sub/x-shifted
	sub w3, w4, w5, asr #31 // sub/w-shifted
	sub x6, sp, w7, sxth #2 // sub/x-extended-w
	sub x8, x9, x10, sxtx #4 // sub/x-extended-x
	sub sp, x11, x12 // sub/x-sp
	sub w13, w14, w15, uxtb #1 // sub/w-extended
	sub wsp, w16, w17 // sub/w-sp
	subs x1, x2, #4095 // subs/x-immediate
	subs w1, w2, #4095 // subs/w-immediate
	subs x1, x2, #-4096 // subs/x-negative
	subs w1, w2, #-4096 // subs/w-negative
	subs x3, x4, x5, asr #63 // subs/x-shifted
	subs w3, w4, w5, asr #31 // subs/w-shifted
	subs x6, sp, w7, sxth #2 // subs/x-extended-w
	subs x8, x9, x10, sxtx #4 // subs/x-extended-x
	subs x11, sp, x12 // subs/x-sp
	subs w13, w14, w15, uxtb #1 // subs/w-extended
	subs w16, wsp, w17 // subs/w-sp
	cmp sp, #1, lsl #12 // cmp/x-immediate
	cmp x18, #-1 // cmp/x-negative
	cmp w18, #1, lsl #12 // cmp/w-immediate
	cmp w18, #-1 // cmp/w-negative
	cmp x19, x20, lsr #3 // cmp/x-shifted
	cmp w19, w20, lsr #3 // cmp/w-shifted
	cmp sp, w21, uxtw // cmp/x-extended-w
	cmp x22, x23, sxtx // cmp/x-extended-x
	cmp sp, x24 // cmp/x-sp
	cmp w25, w26, sxtb // cmp/w-extended
	cmp wsp, w27 // cmp/w-sp
	cmn sp, #1, lsl #12 // cmn/x-immediate
	cmn x18, #-1 // cmn/x-negative
	cmn w18, #1, lsl #12 // cmn/w-immediate
	cmn w18, #-1 // cmn/w-negative
	cmn x19, x20, lsr #3 // cmn/x-shifted
	cmn w19, w20, lsr #3 // cmn/w-shifted
	cmn sp, w21, uxtw // cmn/x-extended-w
	cmn x22, x23, sxtx // cmn/x-extended-x
	cmn sp, x24 // cmn/x-sp
	cmn w25, w26, sxtb // cmn/w-extended
	cmn wsp, w27 // cmn/w-sp
	neg x28, x0, lsl #2 // neg/x
	neg w28, w0, lsl #2 // neg/w
	negs x28, x0, lsl #2 // negs/x
	negs w28, w0, lsl #2 // negs/w
	adc x1, x2, x3 // adc/x
	adc w1, w2, w3 // adc/w
	adcs x1, x2, x3 // adcs/x
	adcs w1, w2, w3 // adcs/w
	sbc x1, x2, x3 // sbc/x
	sbc w1, w2, w3 // sbc/w
	sbcs x1, x2, x3 // sbcs/x
	sbcs w1, w2, w3 // sbcs/w
	ngc x4, x5 // ngc/x
	ngc w4, w5 // ngc/w
	ngcs x4, x5 // ngcs/x
	ngcs w4, w5 // ngcs/w
	and x1, x2, #0xff00ff00ff00ff00 // and/x-immediate
	and w3, w4, #0x80000001 // and/w-immediate
	orr x1, x2, #0xff00ff00ff00ff00 // orr/x-immediate
	orr w3, w4, #0x80000001 // orr/w-immediate
	eor x1, x2, #0xff00ff00ff00ff00 // eor/x-immediate
	eor w3, w4, #0x80000001 // eor/w-immediate
	ands x1, x2, #0xff00ff00ff00ff00 // ands/x-immediate
	ands w3, w4, #0x80000001 // ands/w-immediate
	and x5, x6, x7, ror #7 // and/x-shifted
	and w5, w6, w7, ror #7 // and/w-shifted
	bic x5, x6, x7, ror #7 // bic/x-shifted
	bic w5, w6, w7, ror #7 // bic/w-shifted
	orr x5, x6, x7, ror #7 // orr/x-shifted
	orr w5, w6, w7, ror #7 // orr/w-shifted
	orn x5, x6, x7, ror #7 // orn/x-shifted
	orn w5, w6, w7, ror #7 // orn/w-shifted
	eor x5, x6, x7, ror #7 // eor/x-shifted
	eor w5, w6, w7, ror #7 // eor/w-shifted
	eon x5, x6, x7, ror #7 // eon/x-shifted
	eon w5, w6, w7, ror #7 // eon/w-shifted
	ands x5, x6, x7, ror #7 // ands/x-shifted
	ands w5, w6, w7, ror #7 // ands/w-shifted
	bics x5, x6, x7, ror #7 // bics/x-shifted
	bics w5, w6, w7, ror #7 // bics/w-shifted
	tst x8, #0x3 // tst/x-immediate
	tst w9, #0xfffffff0 // tst/w-immediate
	tst x10, x11, lsl #1 // tst/x-shifted
	tst w10, w11, lsl #1 // tst/w-shifted
	mvn x12, x13, asr #4 // mvn/x
	mvn w12, w13, asr #4 // mvn/w
	movn x1, #0x1234, lsl #48 // movn/x
	movn w2, #0xabcd, lsl #16 // movn/w
	movz x1, #0x1234, lsl #48 // movz/x
	movz w2, #0xabcd, lsl #16 // movz/w
	movk x1, #0x1234, lsl #48 // movk/x
	movk w2, #0xabcd, lsl #16 // movk/w
	mov x3, x4 // mov/x
	mov w5, w6 // mov/w
	mov x7, sp // mov/x-sp
	mov wsp, w8 // mov/w-sp
	mov x9, #0x56780000 // mov/x-wide
	mov x10, #-0x10001 // mov/x-inverted
	mov sp, #0x00ff00ff00ff00ff // mov/x-bitmask
	mov w9, #0x56780000 // mov/w-wide
	mov w10, #-0x10001 // mov/w-inverted
	mov w11, #0x00ff00ff // mov/w-bitmask
	sbfm x1, x2, #3, #60 // sbfm/x
	sbfm w3, w4, #31, #7 // sbfm/w
	bfm x1, x2, #3, #60 // bfm/x
	bfm w3, w4, #31, #7 // bfm/w
	ubfm x1, x2, #3, #60 // ubfm/x
	ubfm w3, w4, #31, #7 // ubfm/w
	asr x5, x6, #63 // asr/x-immediate
	lsr x7, x8, #1 // lsr/x-immediate
	lsl x9, x10, #61 // lsl/x-immediate
	ror x11, x12, #62 // ror/x-immediate
	extr x13, x14, x15, #63 // extr/x
	sbfx x16, x17, #59, #4 // sbfx/x
	ubfx x16, x17, #59, #4 // ubfx/x
	bfxil x16, x17, #59, #4 // bfxil/x
	sbfiz x16, x17, #59, #4 // sbfiz/x
	ubfiz x16, x17, #59, #4 // ubfiz/x
	bfi x16, x17, #59, #4 // bfi/x
	bfc x18, #5, #3 // bfc/x
	asr w5, w6, #31 // asr/w-immediate
	lsr w7, w8, #1 // lsr/w-immediate
	lsl w9, w10, #29 // lsl/w-immediate
	ror w11, w12, #30 // ror/w-immediate
	extr w13, w14, w15, #31 // extr/w
	sbfx w16, w17, #27, #4 // sbfx/w
	ubfx w16, w17, #27, #4 // ubfx/w
	bfxil w16, w17, #27, #4 // bfxil/w
	sbfiz w16, w17, #27, #4 // sbfiz/w
	ubfiz w16, w17, #27, #4 // ubfiz/w
	bfi w16, w17, #27, #4 // bfi/w
	bfc w18, #5, #3 // bfc/w
	sxtb w19, w20 // sxtb/w
	sxtb x21, w22 // sxtb/x
	sxth w19, w20 // sxth/w
	sxth x21, w22 // sxth/x
	uxtb w19, w20 // uxtb/w
	uxtb x21, w22 // uxtb/x
	uxth w19, w20 // uxth/w
	uxth x21, w22 // uxth/x
	sxtw x23, w24 // sxtw
	madd x1, x2, x3, x4 // madd/x
	madd w1, w2, w3, w4 // madd/w
	msub x1, x2, x3, x4 // msub/x
	msub w1, w2, w3, w4 // msub/w
	mul x5, x6, x7 // mul/x
	mul w5, w6, w7 // mul/w
	mneg x5, x6, x7 // mneg/x
	mneg w5, w6, w7 // mneg/w
	smaddl x8, w9, w10, x11 // smaddl
	smsubl x8, w9, w10, x11 // smsubl
	umaddl x8, w9, w10, x11 // umaddl
	umsubl x8, w9, w10, x11 // umsubl
	smull x12, w13, w14 // smull
	smnegl x12, w13, w14 // smnegl
	umull x12, w13, w14 // umull
	umnegl x12, w13, w14 // umnegl
	smulh x15, x16, x17 // smulh
	umulh x15, x16, x17 // umulh
	udiv x18, x19, x20 // udiv/x
	udiv w18, w19, w20 // udiv/w
	sdiv x18, x19, x20 // sdiv/x
	sdiv w18, w19, w20 // sdiv/w
	lslv x18, x19, x20 // lslv/x
	lslv w18, w19, w20 // lslv/w
	lsrv x18, x19, x20 // lsrv/x
	lsrv w18, w19, w20 // lsrv/w
	asrv x18, x19, x20 // asrv/x
	asrv w18, w19, w20 // asrv/w
	rorv x18, x19, x20 // rorv/x
	rorv w18, w19, w20 // rorv/w
	lsl x21, x22, x23 // lsl/x-register
	lsl w21, w22, w23 // lsl/w-register
	lsr x21, x22, x23 // lsr/x-register
	lsr w21, w22, w23 // lsr/w-register
	asr x21, x22, x23 // asr/x-register
	asr w21, w22, w23 // asr/w-register
	ror x21, x22, x23 // ror/x-register
	ror w21, w22, w23 // ror/w-register
	rbit x24, x25 // rbit/x
	rbit w24, w25 // rbit/w
	cnt v24.8b, v25.8b // cnt/v8b
	cnt v24.16b, v25.16b // cnt/v16b
	rbit v24.8b, v25.8b // rbit/v8b
	rbit v24.16b, v25.16b // rbit/v16b
	clz v24.8b, v25.8b // clz/v8b
	clz v24.16b, v25.16b // clz/v16b
	clz v24.4h, v25.4h // clz/v4h
	clz v24.8h, v25.8h // clz/v8h
	clz v24.2s, v25.2s // clz/v2s
	clz v24.4s, v25.4s // clz/v4s
	rev32 v24.8b, v25.8b // rev32/v8b
	rev32 v24.16b, v25.16b // rev32/v16b
	rev32 v24.4h, v25.4h // rev32/v4h
	rev32 v24.8h, v25.8h // rev32/v8h
	rev16 x24, x25 // rev16/x
	rev16 w24, w25 // rev16/w
	rev16 v24.8b, v25.8b // rev16/v8b
	rev16 v24.16b, v25.16b // rev16/v16b
	rev32 x24, x25 // rev32/x
	clz x24, x25 // clz/x
	clz w24, w25 // clz/w
	cls x24, x25 // cls/x
	cls w24, w25 // cls/w
	rev x26, x27 // rev/x
	rev w28, w29 // rev/w
	rev64 x0, x1 // rev64
	rev64 v24.8b, v25.8b // rev64/v8b
	rev64 v24.16b, v25.16b // rev64/v16b
	rev64 v24.4h, v25.4h // rev64/v4h
	rev64 v24.8h, v25.8h // rev64/v8h
	rev64 v24.2s, v25.2s // rev64/v2s
	rev64 v24.4s, v25.4s // rev64/v4s
	crc32b w1, w2, w3 // crc32b
	crc32h w1, w2, w3 // crc32h
	crc32w w1, w2, w3 // crc32w
	crc32x w1, w2, x3 // crc32x
	crc32cb w1, w2, w3 // crc32cb
	crc32ch w1, w2, w3 // crc32ch
	crc32cw w1, w2, w3 // crc32cw
	crc32cx w1, w2, x3 // crc32cx
	csel x1, x2, x3, hs // csel/x
	csel w1, w2, w3, hs // csel/w
	csinc x1, x2, x3, hs // csinc/x
	csinc w1, w2, w3, hs // csinc/w
	csinv x1, x2, x3, hs // csinv/x
	csinv w1, w2, w3, hs // csinv/w
	csneg x1, x2, x3, hs // csneg/x
	csneg w1, w2, w3, hs // csneg/w
	cset x4, lt // cset/x
	cset w4, lt // cset/w
	csetm x4, lt // csetm/x
	csetm w4, lt // csetm/w
	cinc x5, x6, ne // cinc/x
	cinc w5, w6, ne // cinc/w
	cinv x5, x6, ne // cinv/x
	cinv w5, w6, ne // cinv/w
	cneg x5, x6, ne // cneg/x
	cneg w5, w6, ne // cneg/w
	ccmn x7, x8, #15, gt // ccmn/x-register
	ccmn x9, #31, #2, le // ccmn/x-immediate
	ccmn w7, w8, #15, gt // ccmn/w-register
	ccmn w9, #31, #2, le // ccmn/w-immediate
	ccmp x7, x8, #15, gt // ccmp/x-register
	ccmp x9, #31, #2, le // ccmp/x-immediate
	ccmp w7, w8, #15, gt // ccmp/w-register
	ccmp w9, #31, #2, le // ccmp/w-immediate
	adr x1, .+12 // adr
	adrp x2, .+8192 // adrp
	strb w1, [x1, #4095] // strb/w-8-scaled
	strb w2, [x3, #-256] // strb/w-8-unscaled
	strb w4, [x5, #255]! // strb/w-8-pre
	strb w6, [sp], #-8 // strb/w-8-post
	strb w7, [x9, x8] // strb/w-8-register
	sturb w10, [x11, #17] // sturb/w-8
	ldrb w1, [x1, #4095] // ldrb/w-8-scaled
	ldrb w2, [x3, #-256] // ldrb/w-8-unscaled
	ldrb w4, [x5, #255]! // ldrb/w-8-pre
	ldrb w6, [sp], #-8 // ldrb/w-8-post
	ldrb w7, [x9, x8] // ldrb/w-8-register
	ldurb w10, [x11, #17] // ldurb/w-8
	ldrsb x1, [x1, #4095] // ldrsb/x-8-scaled
	ldrsb x2, [x3, #-256] // ldrsb/x-8-unscaled
	ldrsb x4, [x5, #255]! // ldrsb/x-8-pre
	ldrsb x6, [sp], #-8 // ldrsb/x-8-post
	ldrsb x7, [x9, x8] // ldrsb/x-8-register
	ldursb x10, [x11, #17] // ldursb/x-8
	ldrsb w1, [x1, #4095] // ldrsb/w-8-scaled
	ldrsb w2, [x3, #-256] // ldrsb/w-8-unscaled
	ldrsb w4, [x5, #255]! // ldrsb/w-8-pre
	ldrsb w6, [sp], #-8 // ldrsb/w-8-post
	ldrsb w7, [x9, x8] // ldrsb/w-8-register
	ldursb w10, [x11, #17] // ldursb/w-8
	strh w1, [x1, #8190] // strh/w-16-scaled
	strh w2, [x3, #-256] // strh/w-16-unscaled
	strh w4, [x5, #255]! // strh/w-16-pre
	strh w6, [sp], #-8 // strh/w-16-post
	strh w7, [x9, x8, lsl #1] // strh/w-16-register
	sturh w10, [x11, #17] // sturh/w-16
	ldrh w1, [x1, #8190] // ldrh/w-16-scaled
	ldrh w2, [x3, #-256] // ldrh/w-16-unscaled
	ldrh w4, [x5, #255]! // ldrh/w-16-pre
	ldrh w6, [sp], #-8 // ldrh/w-16-post
	ldrh w7, [x9, x8, lsl #1] // ldrh/w-16-register
	ldurh w10, [x11, #17] // ldurh/w-16
	ldrsh x1, [x1, #8190] // ldrsh/x-16-scaled
	ldrsh x2, [x3, #-256] // ldrsh/x-16-unscaled
	ldrsh x4, [x5, #255]! // ldrsh/x-16-pre
	ldrsh x6, [sp], #-8 // ldrsh/x-16-post
	ldrsh x7, [x9, x8, lsl #1] // ldrsh/x-16-register
	ldursh x10, [x11, #17] // ldursh/x-16
	ldrsh w1, [x1, #8190] // ldrsh/w-16-scaled
	ldrsh w2, [x3, #-256] // ldrsh/w-16-unscaled
	ldrsh w4, [x5, #255]! // ldrsh/w-16-pre
	ldrsh w6, [sp], #-8 // ldrsh/w-16-post
	ldrsh w7, [x9, x8, lsl #1] // ldrsh/w-16-register
	ldursh w10, [x11, #17] // ldursh/w-16
	str w1, [x1, #16380] // str/w-32-scaled
	str w2, [x3, #-256] // str/w-32-unscaled
	str w4, [x5, #255]! // str/w-32-pre
	str w6, [sp], #-8 // str/w-32-post
	str w7, [x9, x8, lsl #2] // str/w-32-register
	stur w10, [x11, #17] // stur/w-32
	ldr w1, [x1, #16380] // ldr/w-32-scaled
	ldr w2, [x3, #-256] // ldr/w-32-unscaled
	ldr w4, [x5, #255]! // ldr/w-32-pre
	ldr w6, [sp], #-8 // ldr/w-32-post
	ldr w7, [x9, x8, lsl #2] // ldr/w-32-register
	ldur w10, [x11, #17] // ldur/w-32
	ldrsw x1, [x1, #16380] // ldrsw/x-32-scaled
	ldrsw x2, [x3, #-256] // ldrsw/x-32-unscaled
	ldrsw x4, [x5, #255]! // ldrsw/x-32-pre
	ldrsw x6, [sp], #-8 // ldrsw/x-32-post
	ldrsw x7, [x9, x8, lsl #2] // ldrsw/x-32-register
	ldursw x10, [x11, #17] // ldursw/x-32
	str x1, [x1, #32760] // str/x-64-scaled
	str x2, [x3, #-256] // str/x-64-unscaled
	str x4, [x5, #255]! // str/x-64-pre
	str x6, [sp], #-8 // str/x-64-post
	str x7, [x9, x8, lsl #3] // str/x-64-register
	stur x10, [x11, #17] // stur/x-64
	ldr x1, [x1, #32760] // ldr/x-64-scaled
	ldr x2, [x3, #-256] // ldr/x-64-unscaled
	ldr x4, [x5, #255]! // ldr/x-64-pre
	ldr x6, [sp], #-8 // ldr/x-64-post
	ldr x7, [x9, x8, lsl #3] // ldr/x-64-register
	ldur x10, [x11, #17] // ldur/x-64
	str b1, [x1, #4095] // str/b-8-scaled
	str b2, [x3, #-256] // str/b-8-unscaled
	str b4, [x5, #255]! // str/b-8-pre
	str b6, [sp], #-8 // str/b-8-post
	str b7, [x9, x8] // str/b-8-register
	stur b10, [x11, #17] // stur/b-8
	ldr b1, [x1, #4095] // ldr/b-8-scaled
	ldr b2, [x3, #-256] // ldr/b-8-unscaled
	ldr b4, [x5, #255]! // ldr/b-8-pre
	ldr b6, [sp], #-8 // ldr/b-8-post
	ldr b7, [x9, x8] // ldr/b-8-register
	ldur b10, [x11, #17] // ldur/b-8
	str h1, [x1, #8190] // str/h-16-scaled
	str h2, [x3, #-256] // str/h-16-unscaled
	str h4, [x5, #255]! // str/h-16-pre
	str h6, [sp], #-8 // str/h-16-post
	str h7, [x9, x8, lsl #1] // str/h-16-register
	stur h10, [x11, #17] // stur/h-16
	ldr h1, [x1, #8190] // ldr/h-16-scaled
	ldr h2, [x3, #-256] // ldr/h-16-unscaled
	ldr h4, [x5, #255]! // ldr/h-16-pre
	ldr h6, [sp], #-8 // ldr/h-16-post
	ldr h7, [x9, x8, lsl #1] // ldr/h-16-register
	ldur h10, [x11, #17] // ldur/h-16
	str s1, [x1, #16380] // str/s-32-scaled
	str s2, [x3, #-256] // str/s-32-unscaled
	str s4, [x5, #255]! // str/s-32-pre
	str s6, [sp], #-8 // str/s-32-post
	str s7, [x9, x8, lsl #2] // str/s-32-register
	stur s10, [x11, #17] // stur/s-32
	ldr s1, [x1, #16380] // ldr/s-32-scaled
	ldr s2, [x3, #-256] // ldr/s-32-unscaled
	ldr s4, [x5, #255]! // ldr/s-32-pre
	ldr s6, [sp], #-8 // ldr/s-32-post
	ldr s7, [x9, x8, lsl #2] // ldr/s-32-register
	ldur s10, [x11, #17] // ldur/s-32
	str d1, [x1, #32760] // str/d-64-scaled
	str d2, [x3, #-256] // str/d-64-unscaled
	str d4, [x5, #255]! // str/d-64-pre
	str d6, [sp], #-8 // str/d-64-post
	str d7, [x9, x8, lsl #3] // str/d-64-register
	stur d10, [x11, #17] // stur/d-64
	ldr d1, [x1, #32760] // ldr/d-64-scaled
	ldr d2, [x3, #-256] // ldr/d-64-unscaled
	ldr d4, [x5, #255]! // ldr/d-64-pre
	ldr d6, [sp], #-8 // ldr/d-64-post
	ldr d7, [x9, x8, lsl #3] // ldr/d-64-register
	ldur d10, [x11, #17] // ldur/d-64
	str q1, [x1, #65520] // str/q-128-scaled
	str q2, [x3, #-256] // str/q-128-unscaled
	str q4, [x5, #255]! // str/q-128-pre
	str q6, [sp], #-8 // str/q-128-post
	str q7, [x9, x8, lsl #4] // str/q-128-register
	stur q10, [x11, #17] // stur/q-128
	ldr q1, [x1, #65520] // ldr/q-128-scaled
	ldr q2, [x3, #-256] // ldr/q-128-unscaled
	ldr q4, [x5, #255]! // ldr/q-128-pre
	ldr q6, [sp], #-8 // ldr/q-128-post
	ldr q7, [x9, x8, lsl #4] // ldr/q-128-register
	ldur q10, [x11, #17] // ldur/q-128
	prfm pldl1keep, [x1, #8] // prfm/scaled
	prfm pstl2strm, [x2, w3, sxtw #3] // prfm/register
	prfm #5, .+16 // prfm/literal
	prfum pldl2keep, [x5, #255] // prfum
	sttrb w12, [x13, #-9] // sttrb/w-00
	ldtrb w12, [x13, #-9] // ldtrb/w-00
	ldtrsb x12, [x13, #-9] // ldtrsb/x-00
	ldtrsb w12, [x13, #-9] // ldtrsb/w-00
	sttrh w12, [x13, #-9] // sttrh/w-01
	ldtrh w12, [x13, #-9] // ldtrh/w-01
	ldtrsh x12, [x13, #-9] // ldtrsh/x-01
	ldtrsh w12, [x13, #-9] // ldtrsh/w-01
	sttr w12, [x13, #-9] // sttr/w-10
	ldtr w12, [x13, #-9] // ldtr/w-10
	ldtrsw x12, [x13, #-9] // ldtrsw/x-10
	sttr x12, [x13, #-9] // sttr/x-11
	ldtr x12, [x13, #-9] // ldtr/x-11
	ldr w14, .-1048576 // ldr/w-literal
	ldr x14, .-1048576 // ldr/x-literal
	ldrsw x14, .-1048576 // ldrsw/x-literal
	ldr s14, .-1048576 // ldr/s-literal
	ldr d14, .-1048576 // ldr/d-literal
	ldr q14, .-1048576 // ldr/q-literal
	stp w0, w1, [x2, #-256] // stp/w-32
	stp w0, w1, [sp, #-8]! // stp/w-32-pre
	stp w0, w1, [x3], #252 // stp/w-32-post
	stnp w4, w5, [x6, #32] // stnp/w-32
	ldp w0, w1, [x2, #-256] // ldp/w-32
	ldp w0, w1, [sp, #-8]! // ldp/w-32-pre
	ldp w0, w1, [x3], #252 // ldp/w-32-post
	ldnp w4, w5, [x6, #32] // ldnp/w-32
	ldpsw x0, x1, [x2, #-256] // ldpsw/x-32
	ldpsw x0, x1, [sp, #-8]! // ldpsw/x-32-pre
	ldpsw x0, x1, [x3], #252 // ldpsw/x-32-post
	stp x0, x1, [x2, #-512] // stp/x-64
	stp x0, x1, [sp, #-16]! // stp/x-64-pre
	stp x0, x1, [x3], #504 // stp/x-64-post
	stnp x4, x5, [x6, #64] // stnp/x-64
	ldp x0, x1, [x2, #-512] // ldp/x-64
	ldp x0, x1, [sp, #-16]! // ldp/x-64-pre
	ldp x0, x1, [x3], #504 // ldp/x-64-post
	ldnp x4, x5, [x6, #64] // ldnp/x-64
	stp s0, s1, [x2, #-256] // stp/s-32
	stp s0, s1, [sp, #-8]! // stp/s-32-pre
	stp s0, s1, [x3], #252 // stp/s-32-post
	stnp s4, s5, [x6, #32] // stnp/s-32
	ldp s0, s1, [x2, #-256] // ldp/s-32
	ldp s0, s1, [sp, #-8]! // ldp/s-32-pre
	ldp s0, s1, [x3], #252 // ldp/s-32-post
	ldnp s4, s5, [x6, #32] // ldnp/s-32
	stp d0, d1, [x2, #-512] // stp/d-64
	stp d0, d1, [sp, #-16]! // stp/d-64-pre
	stp d0, d1, [x3], #504 // stp/d-64-post
	stnp d4, d5, [x6, #64] // stnp/d-64
	ldp d0, d1, [x2, #-512] // ldp/d-64
	ldp d0, d1, [sp, #-16]! // ldp/d-64-pre
	ldp d0, d1, [x3], #504 // ldp/d-64-post
	ldnp d4, d5, [x6, #64] // ldnp/d-64
	stp q0, q1, [x2, #-1024] // stp/q-128
	stp q0, q1, [sp, #-32]! // stp/q-128-pre
	stp q0, q1, [x3], #1008 // stp/q-128-post
	stnp q4, q5, [x6, #128] // stnp/q-128
	ldp q0, q1, [x2, #-1024] // ldp/q-128
	ldp q0, q1, [sp, #-32]! // ldp/q-128-pre
	ldp q0, q1, [x3], #1008 // ldp/q-128-post
	ldnp q4, q5, [x6, #128] // ldnp/q-128
	stxrb w1, w2, [x3] // stxrb/w-00
	stlxrb w1, w2, [x3] // stlxrb/w-00
	ldxrb w4, [sp, #0] // ldxrb/w-00
	ldaxrb w4, [sp, #0] // ldaxrb/w-00
	stlrb w5, [x6] // stlrb/w-00
	ldarb w5, [x6] // ldarb/w-00
	stxrh w1, w2, [x3] // stxrh/w-01
	stlxrh w1, w2, [x3] // stlxrh/w-01
	ldxrh w4, [sp, #0] // ldxrh/w-01
	ldaxrh w4, [sp, #0] // ldaxrh/w-01
	stlrh w5, [x6] // stlrh/w-01
	ldarh w5, [x6] // ldarh/w-01
	stxr w1, w2, [x3] // stxr/w-10
	stlxr w1, w2, [x3] // stlxr/w-10
	ldxr w4, [sp, #0] // ldxr/w-10
	ldaxr w4, [sp, #0] // ldaxr/w-10
	stlr w5, [x6] // stlr/w-10
	ldar w5, [x6] // ldar/w-10
	stxr w1, x2, [x3] // stxr/x-11
	stlxr w1, x2, [x3] // stlxr/x-11
	ldxr x4, [sp, #0] // ldxr/x-11
	ldaxr x4, [sp, #0] // ldaxr/x-11
	stlr x5, [x6] // stlr/x-11
	ldar x5, [x6] // ldar/x-11
	stxp w7, w8, w9, [x10] // stxp/w
	stlxp w7, w8, w9, [x10] // stlxp/w
	ldxp w11, w12, [x13] // ldxp/w
	ldaxp w11, w12, [x13] // ldaxp/w
	stxp w7, x8, x9, [x10] // stxp/x
	stlxp w7, x8, x9, [x10] // stlxp/x
	ldxp x11, x12, [x13] // ldxp/x
	ldaxp x11, x12, [x13] // ldaxp/x
	casb w1, w2, [x3] // casb/w-00
	swpb w4, w5, [sp] // swpb/w-00
	ldaddb w6, w7, [x8] // ldaddb/w-00
	staddb w9, [x10] // staddb/w-00
	ldclrb w6, w7, [x8] // ldclrb/w-00
	stclrb w9, [x10] // stclrb/w-00
	ldeorb w6, w7, [x8] // ldeorb/w-00
	steorb w9, [x10] // steorb/w-00
	ldsetb w6, w7, [x8] // ldsetb/w-00
	stsetb w9, [x10] // stsetb/w-00
	ldsmaxb w6, w7, [x8] // ldsmaxb/w-00
	stsmaxb w9, [x10] // stsmaxb/w-00
	ldsminb w6, w7, [x8] // ldsminb/w-00
	stsminb w9, [x10] // stsminb/w-00
	ldumaxb w6, w7, [x8] // ldumaxb/w-00
	stumaxb w9, [x10] // stumaxb/w-00
	lduminb w6, w7, [x8] // lduminb/w-00
	stuminb w9, [x10] // stuminb/w-00
	casab w1, w2, [x3] // casab/w-00
	swpab w4, w5, [sp] // swpab/w-00
	ldaddab w6, w7, [x8] // ldaddab/w-00
	ldclrab w6, w7, [x8] // ldclrab/w-00
	ldeorab w6, w7, [x8] // ldeorab/w-00
	ldsetab w6, w7, [x8] // ldsetab/w-00
	ldsmaxab w6, w7, [x8] // ldsmaxab/w-00
	ldsminab w6, w7, [x8] // ldsminab/w-00
	ldumaxab w6, w7, [x8] // ldumaxab/w-00
	lduminab w6, w7, [x8] // lduminab/w-00
	caslb w1, w2, [x3] // caslb/w-00
	swplb w4, w5, [sp] // swplb/w-00
	ldaddlb w6, w7, [x8] // ldaddlb/w-00
	staddlb w9, [x10] // staddlb/w-00
	ldclrlb w6, w7, [x8] // ldclrlb/w-00
	stclrlb w9, [x10] // stclrlb/w-00
	ldeorlb w6, w7, [x8] // ldeorlb/w-00
	steorlb w9, [x10] // steorlb/w-00
	ldsetlb w6, w7, [x8] // ldsetlb/w-00
	stsetlb w9, [x10] // stsetlb/w-00
	ldsmaxlb w6, w7, [x8] // ldsmaxlb/w-00
	stsmaxlb w9, [x10] // stsmaxlb/w-00
	ldsminlb w6, w7, [x8] // ldsminlb/w-00
	stsminlb w9, [x10] // stsminlb/w-00
	ldumaxlb w6, w7, [x8] // ldumaxlb/w-00
	stumaxlb w9, [x10] // stumaxlb/w-00
	lduminlb w6, w7, [x8] // lduminlb/w-00
	stuminlb w9, [x10] // stuminlb/w-00
	casalb w1, w2, [x3] // casalb/w-00
	swpalb w4, w5, [sp] // swpalb/w-00
	ldaddalb w6, w7, [x8] // ldaddalb/w-00
	ldclralb w6, w7, [x8] // ldclralb/w-00
	ldeoralb w6, w7, [x8] // ldeoralb/w-00
	ldsetalb w6, w7, [x8] // ldsetalb/w-00
	ldsmaxalb w6, w7, [x8] // ldsmaxalb/w-00
	ldsminalb w6, w7, [x8] // ldsminalb/w-00
	ldumaxalb w6, w7, [x8] // ldumaxalb/w-00
	lduminalb w6, w7, [x8] // lduminalb/w-00
	cash w1, w2, [x3] // cash/w-01
	swph w4, w5, [sp] // swph/w-01
	ldaddh w6, w7, [x8] // ldaddh/w-01
	staddh w9, [x10] // staddh/w-01
	ldclrh w6, w7, [x8] // ldclrh/w-01
	stclrh w9, [x10] // stclrh/w-01
	ldeorh w6, w7, [x8] // ldeorh/w-01
	steorh w9, [x10] // steorh/w-01
	ldseth w6, w7, [x8] // ldseth/w-01
	stseth w9, [x10] // stseth/w-01
	ldsmaxh w6, w7, [x8] // ldsmaxh/w-01
	stsmaxh w9, [x10] // stsmaxh/w-01
	ldsminh w6, w7, [x8] // ldsminh/w-01
	stsminh w9, [x10] // stsminh/w-01
	ldumaxh w6, w7, [x8] // ldumaxh/w-01
	stumaxh w9, [x10] // stumaxh/w-01
	lduminh w6, w7, [x8] // lduminh/w-01
	stuminh w9, [x10] // stuminh/w-01
	casah w1, w2, [x3] // casah/w-01
	swpah w4, w5, [sp] // swpah/w-01
	ldaddah w6, w7, [x8] // ldaddah/w-01
	ldclrah w6, w7, [x8] // ldclrah/w-01
	ldeorah w6, w7, [x8] // ldeorah/w-01
	ldsetah w6, w7, [x8] // ldsetah/w-01
	ldsmaxah w6, w7, [x8] // ldsmaxah/w-01
	ldsminah w6, w7, [x8] // ldsminah/w-01
	ldumaxah w6, w7, [x8] // ldumaxah/w-01
	lduminah w6, w7, [x8] // lduminah/w-01
	caslh w1, w2, [x3] // caslh/w-01
	swplh w4, w5, [sp] // swplh/w-01
	ldaddlh w6, w7, [x8] // ldaddlh/w-01
	staddlh w9, [x10] // staddlh/w-01
	ldclrlh w6, w7, [x8] // ldclrlh/w-01
	stclrlh w9, [x10] // stclrlh/w-01
	ldeorlh w6, w7, [x8] // ldeorlh/w-01
	steorlh w9, [x10] // steorlh/w-01
	ldsetlh w6, w7, [x8] // ldsetlh/w-01
	stsetlh w9, [x10] // stsetlh/w-01
	ldsmaxlh w6, w7, [x8] // ldsmaxlh/w-01
	stsmaxlh w9, [x10] // stsmaxlh/w-01
	ldsminlh w6, w7, [x8] // ldsminlh/w-01
	stsminlh w9, [x10] // stsminlh/w-01
	ldumaxlh w6, w7, [x8] // ldumaxlh/w-01
	stumaxlh w9, [x10] // stumaxlh/w-01
	lduminlh w6, w7, [x8] // lduminlh/w-01
	stuminlh w9, [x10] // stuminlh/w-01
	casalh w1, w2, [x3] // casalh/w-01
	swpalh w4, w5, [sp] // swpalh/w-01
	ldaddalh w6, w7, [x8] // ldaddalh/w-01
	ldclralh w6, w7, [x8] // ldclralh/w-01
	ldeoralh w6, w7, [x8] // ldeoralh/w-01
	ldsetalh w6, w7, [x8] // ldsetalh/w-01
	ldsmaxalh w6, w7, [x8] // ldsmaxalh/w-01
	ldsminalh w6, w7, [x8] // ldsminalh/w-01
	ldumaxalh w6, w7, [x8] // ldumaxalh/w-01
	lduminalh w6, w7, [x8] // lduminalh/w-01
	cas w1, w2, [x3] // cas/w-10
	swp w4, w5, [sp] // swp/w-10
	ldadd w6, w7, [x8] // ldadd/w-10
	stadd w9, [x10] // stadd/w-10
	ldclr w6, w7, [x8] // ldclr/w-10
	stclr w9, [x10] // stclr/w-10
	ldeor w6, w7, [x8] // ldeor/w-10
	steor w9, [x10] // steor/w-10
	ldset w6, w7, [x8] // ldset/w-10
	stset w9, [x10] // stset/w-10
	ldsmax w6, w7, [x8] // ldsmax/w-10
	stsmax w9, [x10] // stsmax/w-10
	ldsmin w6, w7, [x8] // ldsmin/w-10
	stsmin w9, [x10] // stsmin/w-10
	ldumax w6, w7, [x8] // ldumax/w-10
	stumax w9, [x10] // stumax/w-10
	ldumin w6, w7, [x8] // ldumin/w-10
	stumin w9, [x10] // stumin/w-10
	casa w1, w2, [x3] // casa/w-10
	swpa w4, w5, [sp] // swpa/w-10
	ldadda w6, w7, [x8] // ldadda/w-10
	ldclra w6, w7, [x8] // ldclra/w-10
	ldeora w6, w7, [x8] // ldeora/w-10
	ldseta w6, w7, [x8] // ldseta/w-10
	ldsmaxa w6, w7, [x8] // ldsmaxa/w-10
	ldsmina w6, w7, [x8] // ldsmina/w-10
	ldumaxa w6, w7, [x8] // ldumaxa/w-10
	ldumina w6, w7, [x8] // ldumina/w-10
	casl w1, w2, [x3] // casl/w-10
	swpl w4, w5, [sp] // swpl/w-10
	ldaddl w6, w7, [x8] // ldaddl/w-10
	staddl w9, [x10] // staddl/w-10
	ldclrl w6, w7, [x8] // ldclrl/w-10
	stclrl w9, [x10] // stclrl/w-10
	ldeorl w6, w7, [x8] // ldeorl/w-10
	steorl w9, [x10] // steorl/w-10
	ldsetl w6, w7, [x8] // ldsetl/w-10
	stsetl w9, [x10] // stsetl/w-10
	ldsmaxl w6, w7, [x8] // ldsmaxl/w-10
	stsmaxl w9, [x10] // stsmaxl/w-10
	ldsminl w6, w7, [x8] // ldsminl/w-10
	stsminl w9, [x10] // stsminl/w-10
	ldumaxl w6, w7, [x8] // ldumaxl/w-10
	stumaxl w9, [x10] // stumaxl/w-10
	lduminl w6, w7, [x8] // lduminl/w-10
	stuminl w9, [x10] // stuminl/w-10
	casal w1, w2, [x3] // casal/w-10
	swpal w4, w5, [sp] // swpal/w-10
	ldaddal w6, w7, [x8] // ldaddal/w-10
	ldclral w6, w7, [x8] // ldclral/w-10
	ldeoral w6, w7, [x8] // ldeoral/w-10
	ldsetal w6, w7, [x8] // ldsetal/w-10
	ldsmaxal w6, w7, [x8] // ldsmaxal/w-10
	ldsminal w6, w7, [x8] // ldsminal/w-10
	ldumaxal w6, w7, [x8] // ldumaxal/w-10
	lduminal w6, w7, [x8] // lduminal/w-10
	cas x1, x2, [x3] // cas/x-11
	swp x4, x5, [sp] // swp/x-11
	ldadd x6, x7, [x8] // ldadd/x-11
	stadd x9, [x10] // stadd/x-11
	ldclr x6, x7, [x8] // ldclr/x-11
	stclr x9, [x10] // stclr/x-11
	ldeor x6, x7, [x8] // ldeor/x-11
	steor x9, [x10] // steor/x-11
	ldset x6, x7, [x8] // ldset/x-11
	stset x9, [x10] // stset/x-11
	ldsmax x6, x7, [x8] // ldsmax/x-11
	stsmax x9, [x10] // stsmax/x-11
	ldsmin x6, x7, [x8] // ldsmin/x-11
	stsmin x9, [x10] // stsmin/x-11
	ldumax x6, x7, [x8] // ldumax/x-11
	stumax x9, [x10] // stumax/x-11
	ldumin x6, x7, [x8] // ldumin/x-11
	stumin x9, [x10] // stumin/x-11
	casa x1, x2, [x3] // casa/x-11
	swpa x4, x5, [sp] // swpa/x-11
	ldadda x6, x7, [x8] // ldadda/x-11
	ldclra x6, x7, [x8] // ldclra/x-11
	ldeora x6, x7, [x8] // ldeora/x-11
	ldseta x6, x7, [x8] // ldseta/x-11
	ldsmaxa x6, x7, [x8] // ldsmaxa/x-11
	ldsmina x6, x7, [x8] // ldsmina/x-11
	ldumaxa x6, x7, [x8] // ldumaxa/x-11
	ldumina x6, x7, [x8] // ldumina/x-11
	casl x1, x2, [x3] // casl/x-11
	swpl x4, x5, [sp] // swpl/x-11
	ldaddl x6, x7, [x8] // ldaddl/x-11
	staddl x9, [x10] // staddl/x-11
	ldclrl x6, x7, [x8] // ldclrl/x-11
	stclrl x9, [x10] // stclrl/x-11
	ldeorl x6, x7, [x8] // ldeorl/x-11
	steorl x9, [x10] // steorl/x-11
	ldsetl x6, x7, [x8] // ldsetl/x-11
	stsetl x9, [x10] // stsetl/x-11
	ldsmaxl x6, x7, [x8] // ldsmaxl/x-11
	stsmaxl x9, [x10] // stsmaxl/x-11
	ldsminl x6, x7, [x8] // ldsminl/x-11
	stsminl x9, [x10] // stsminl/x-11
	ldumaxl x6, x7, [x8] // ldumaxl/x-11
	stumaxl x9, [x10] // stumaxl/x-11
	lduminl x6, x7, [x8] // lduminl/x-11
	stuminl x9, [x10] // stuminl/x-11
	casal x1, x2, [x3] // casal/x-11
	swpal x4, x5, [sp] // swpal/x-11
	ldaddal x6, x7, [x8] // ldaddal/x-11
	ldclral x6, x7, [x8] // ldclral/x-11
	ldeoral x6, x7, [x8] // ldeoral/x-11
	ldsetal x6, x7, [x8] // ldsetal/x-11
	ldsmaxal x6, x7, [x8] // ldsmaxal/x-11
	ldsminal x6, x7, [x8] // ldsminal/x-11
	ldumaxal x6, x7, [x8] // ldumaxal/x-11
	lduminal x6, x7, [x8] // lduminal/x-11
	b .+0x7fffffc // b
	bl .-0x8000000 // bl
	b.eq .+0 // b.eq
	b.ne .+4 // b.ne
	b.cs .+8 // b.cs
	b.cc .+12 // b.cc
	b.mi .+16 // b.mi
	b.pl .+20 // b.pl
	b.vs .+24 // b.vs
	b.vc .+28 // b.vc
	b.hi .+32 // b.hi
	b.ls .+36 // b.ls
	b.ge .+40 // b.ge
	b.lt .+44 // b.lt
	b.gt .+48 // b.gt
	b.le .+52 // b.le
	b.al .+56 // b.al
	b.nv .+60 // b.nv
	b.hs .+4 // b.hs
	b.lo .+4 // b.lo
	beq .-4 // beq
	bne .-4 // bne
	bcs .-4 // bcs
	bcc .-4 // bcc
	bmi .-4 // bmi
	bpl .-4 // bpl
	bvs .-4 // bvs
	bvc .-4 // bvc
	bhi .-4 // bhi
	bls .-4 // bls
	bge .-4 // bge
	blt .-4 // blt
	bgt .-4 // bgt
	ble .-4 // ble
	bhs .-4 // bhs
	blo .-4 // blo
	cbz x1, .+0xffffc // cbz/x
	cbz w1, .+0xffffc // cbz/w
	cbnz x1, .+0xffffc // cbnz/x
	cbnz w1, .+0xffffc // cbnz/w
	tbz x2, #63, .-0x8000 // tbz/x
	tbz w3, #31, .+0x7ffc // tbz/w
	tbnz x2, #63, .-0x8000 // tbnz/x
	tbnz w3, #31, .+0x7ffc // tbnz/w
	br x4 // br
	blr x5 // blr
	ret // ret
	ret x6 // ret/register
	eret // eret
	svc #0xffff // svc
	hvc #0xffff // hvc
	smc #0xffff // smc
	brk #0xffff // brk
	hlt #0xffff // hlt
	udf #0x1234 // udf
	nop // nop
	yield // yield
	wfe // wfe
	wfi // wfi
	sev // sev
	sevl // sevl
	hint #127 // hint
	clrex // clrex
	clrex #3 // clrex/immediate
	dsb #5 // dsb
	dmb ishld // dmb
	isb // isb
	isb sy // isb/option
	ssbb // ssbb
	pssbb // pssbb
	sb // sb
	mrs x1, tpidr_el0 // mrs
	msr s3_3_c13_c0_2, x2 // msr
	msr daifclr, #15 // msr/pstate
	fmov s1, s2 // fmov/s
	fmov s3, #-1.9375 // fmov/s-immediate
	fmov d1, d2 // fmov/d
	fmov d3, #-1.9375 // fmov/d-immediate
	fmov h1, h2 // fmov/h
	fmov h3, #-1.9375 // fmov/h-immediate
	fmov w4, s5 // fmov/w-s
	fmov s6, w7 // fmov/s-w
	fmov x4, d5 // fmov/x-d
	fmov d6, x7 // fmov/d-x
	fmov w4, h5 // fmov/w-h
	fmov h6, w7 // fmov/h-w
	fmov x4, h5 // fmov/x-h
	fmov h6, x7 // fmov/h-x
	fmul s8, s9, s10 // fmul/s
	fmul d8, d9, d10 // fmul/d
	fmul h8, h9, h10 // fmul/h
	fdiv s8, s9, s10 // fdiv/s
	fdiv d8, d9, d10 // fdiv/d
	fdiv h8, h9, h10 // fdiv/h
	fadd s8, s9, s10 // fadd/s
	fadd d8, d9, d10 // fadd/d
	fadd h8, h9, h10 // fadd/h
	fsub s8, s9, s10 // fsub/s
	fsub d8, d9, d10 // fsub/d
	fsub h8, h9, h10 // fsub/h
	fmax s8, s9, s10 // fmax/s
	fmax d8, d9, d10 // fmax/d
	fmax h8, h9, h10 // fmax/h
	fmin s8, s9, s10 // fmin/s
	fmin d8, d9, d10 // fmin/d
	fmin h8, h9, h10 // fmin/h
	fmaxnm s8, s9, s10 // fmaxnm/s
	fmaxnm d8, d9, d10 // fmaxnm/d
	fmaxnm h8, h9, h10 // fmaxnm/h
	fminnm s8, s9, s10 // fminnm/s
	fminnm d8, d9, d10 // fminnm/d
	fminnm h8, h9, h10 // fminnm/h
	fnmul s8, s9, s10 // fnmul/s
	fnmul d8, d9, d10 // fnmul/d
	fnmul h8, h9, h10 // fnmul/h
	fabs s11, s12 // fabs/s
	fabs d11, d12 // fabs/d
	fabs h11, h12 // fabs/h
	fneg s11, s12 // fneg/s
	fneg d11, d12 // fneg/d
	fneg h11, h12 // fneg/h
	fsqrt s11, s12 // fsqrt/s
	fsqrt d11, d12 // fsqrt/d
	fsqrt h11, h12 // fsqrt/h
	frintn s11, s12 // frintn/s
	frintn d11, d12 // frintn/d
	frintn h11, h12 // frintn/h
	frintp s11, s12 // frintp/s
	frintp d11, d12 // frintp/d
	frintp h11, h12 // frintp/h
	frintm s11, s12 // frintm/s
	frintm d11, d12 // frintm/d
	frintm h11, h12 // frintm/h
	frintz s11, s12 // frintz/s
	frintz d11, d12 // frintz/d
	frintz h11, h12 // frintz/h
	frinta s11, s12 // frinta/s
	frinta d11, d12 // frinta/d
	frinta h11, h12 // frinta/h
	frintx s11, s12 // frintx/s
	frintx d11, d12 // frintx/d
	frintx h11, h12 // frintx/h
	frinti s11, s12 // frinti/s
	frinti d11, d12 // frinti/d
	frinti h11, h12 // frinti/h
	fcvt s13, d14 // fcvt/s-d
	fcvt s13, h14 // fcvt/s-h
	fcvt d13, s14 // fcvt/d-s
	fcvt d13, h14 // fcvt/d-h
	fcvt h13, s14 // fcvt/h-s
	fcvt h13, d14 // fcvt/h-d
	fmadd s15, s16, s17, s18 // fmadd/s
	fmadd d15, d16, d17, d18 // fmadd/d
	fmadd h15, h16, h17, h18 // fmadd/h
	fmsub s15, s16, s17, s18 // fmsub/s
	fmsub d15, d16, d17, d18 // fmsub/d
	fmsub h15, h16, h17, h18 // fmsub/h
	fnmadd s15, s16, s17, s18 // fnmadd/s
	fnmadd d15, d16, d17, d18 // fnmadd/d
	fnmadd h15, h16, h17, h18 // fnmadd/h
	fnmsub s15, s16, s17, s18 // fnmsub/s
	fnmsub d15, d16, d17, d18 // fnmsub/d
	fnmsub h15, h16, h17, h18 // fnmsub/h
	fcmp s19, s20 // fcmp/s
	fcmp s21, #0.0 // fcmp/s-zero
	fcmp d19, d20 // fcmp/d
	fcmp d21, #0.0 // fcmp/d-zero
	fcmp h19, h20 // fcmp/h
	fcmp h21, #0.0 // fcmp/h-zero
	fcmpe s19, s20 // fcmpe/s
	fcmpe s21, #0.0 // fcmpe/s-zero
	fcmpe d19, d20 // fcmpe/d
	fcmpe d21, #0.0 // fcmpe/d-zero
	fcmpe h19, h20 // fcmpe/h
	fcmpe h21, #0.0 // fcmpe/h-zero
	fccmp s22, s23, #8, mi // fccmp/s
	fccmp d22, d23, #8, mi // fccmp/d
	fccmp h22, h23, #8, mi // fccmp/h
	fccmpe s22, s23, #8, mi // fccmpe/s
	fccmpe d22, d23, #8, mi // fccmpe/d
	fccmpe h22, h23, #8, mi // fccmpe/h
	fcsel s24, s25, s26, vc // fcsel/s
	fcsel d24, d25, d26, vc // fcsel/d
	fcsel h24, h25, h26, vc // fcsel/h
	fcvtns w27, s28 // fcvtns/w-s
	fcvtns w27, d28 // fcvtns/w-d
	fcvtns w27, h28 // fcvtns/w-h
	fcvtns x27, s28 // fcvtns/x-s
	fcvtns x27, d28 // fcvtns/x-d
	fcvtns x27, h28 // fcvtns/x-h
	fcvtnu w27, s28 // fcvtnu/w-s
	fcvtnu w27, d28 // fcvtnu/w-d
	fcvtnu w27, h28 // fcvtnu/w-h
	fcvtnu x27, s28 // fcvtnu/x-s
	fcvtnu x27, d28 // fcvtnu/x-d
	fcvtnu x27, h28 // fcvtnu/x-h
	fcvtas w27, s28 // fcvtas/w-s
	fcvtas w27, d28 // fcvtas/w-d
	fcvtas w27, h28 // fcvtas/w-h
	fcvtas x27, s28 // fcvtas/x-s
	fcvtas x27, d28 // fcvtas/x-d
	fcvtas x27, h28 // fcvtas/x-h
	fcvtau w27, s28 // fcvtau/w-s
	fcvtau w27, d28 // fcvtau/w-d
	fcvtau w27, h28 // fcvtau/w-h
	fcvtau x27, s28 // fcvtau/x-s
	fcvtau x27, d28 // fcvtau/x-d
	fcvtau x27, h28 // fcvtau/x-h
	fcvtps w27, s28 // fcvtps/w-s
	fcvtps w27, d28 // fcvtps/w-d
	fcvtps w27, h28 // fcvtps/w-h
	fcvtps x27, s28 // fcvtps/x-s
	fcvtps x27, d28 // fcvtps/x-d
	fcvtps x27, h28 // fcvtps/x-h
	fcvtpu w27, s28 // fcvtpu/w-s
	fcvtpu w27, d28 // fcvtpu/w-d
	fcvtpu w27, h28 // fcvtpu/w-h
	fcvtpu x27, s28 // fcvtpu/x-s
	fcvtpu x27, d28 // fcvtpu/x-d
	fcvtpu x27, h28 // fcvtpu/x-h
	fcvtms w27, s28 // fcvtms/w-s
	fcvtms w27, d28 // fcvtms/w-d
	fcvtms w27, h28 // fcvtms/w-h
	fcvtms x27, s28 // fcvtms/x-s
	fcvtms x27, d28 // fcvtms/x-d
	fcvtms x27, h28 // fcvtms/x-h
	fcvtmu w27, s28 // fcvtmu/w-s
	fcvtmu w27, d28 // fcvtmu/w-d
	fcvtmu w27, h28 // fcvtmu/w-h
	fcvtmu x27, s28 // fcvtmu/x-s
	fcvtmu x27, d28 // fcvtmu/x-d
	fcvtmu x27, h28 // fcvtmu/x-h
	fcvtzs w27, s28 // fcvtzs/w-s
	fcvtzs w27, d28 // fcvtzs/w-d
	fcvtzs w27, h28 // fcvtzs/w-h
	fcvtzs x27, s28 // fcvtzs/x-s
	fcvtzs x27, d28 // fcvtzs/x-d
	fcvtzs x27, h28 // fcvtzs/x-h
	fcvtzu w27, s28 // fcvtzu/w-s
	fcvtzu w27, d28 // fcvtzu/w-d
	fcvtzu w27, h28 // fcvtzu/w-h
	fcvtzu x27, s28 // fcvtzu/x-s
	fcvtzu x27, d28 // fcvtzu/x-d
	fcvtzu x27, h28 // fcvtzu/x-h
	scvtf s29, w30 // scvtf/s-w
	scvtf d29, w30 // scvtf/d-w
	scvtf h29, w30 // scvtf/h-w
	scvtf s29, x30 // scvtf/s-x
	scvtf d29, x30 // scvtf/d-x
	scvtf h29, x30 // scvtf/h-x
	ucvtf s29, w30 // ucvtf/s-w
	ucvtf d29, w30 // ucvtf/d-w
	ucvtf h29, w30 // ucvtf/h-w
	ucvtf s29, x30 // ucvtf/s-x
	ucvtf d29, x30 // ucvtf/d-x
	ucvtf h29, x30 // ucvtf/h-x
	fcvtzs w0, s1, #32 // fcvtzs/w-s-fixed
	fcvtzs w0, d1, #32 // fcvtzs/w-d-fixed
	fcvtzs w0, h1, #32 // fcvtzs/w-h-fixed
	fcvtzs x0, s1, #64 // fcvtzs/x-s-fixed
	fcvtzs x0, d1, #64 // fcvtzs/x-d-fixed
	fcvtzs x0, h1, #64 // fcvtzs/x-h-fixed
	fcvtzu w0, s1, #32 // fcvtzu/w-s-fixed
	fcvtzu w0, d1, #32 // fcvtzu/w-d-fixed
	fcvtzu w0, h1, #32 // fcvtzu/w-h-fixed
	fcvtzu x0, s1, #64 // fcvtzu/x-s-fixed
	fcvtzu x0, d1, #64 // fcvtzu/x-d-fixed
	fcvtzu x0, h1, #64 // fcvtzu/x-h-fixed
	scvtf s0, w1, #32 // scvtf/s-w-fixed
	scvtf d0, w1, #32 // scvtf/d-w-fixed
	scvtf h0, w1, #32 // scvtf/h-w-fixed
	scvtf s0, x1, #64 // scvtf/s-x-fixed
	scvtf d0, x1, #64 // scvtf/d-x-fixed
	scvtf h0, x1, #64 // scvtf/h-x-fixed
	ucvtf s0, w1, #32 // ucvtf/s-w-fixed
	ucvtf d0, w1, #32 // ucvtf/d-w-fixed
	ucvtf h0, w1, #32 // ucvtf/h-w-fixed
	ucvtf s0, x1, #64 // ucvtf/s-x-fixed
	ucvtf d0, x1, #64 // ucvtf/d-x-fixed
	ucvtf h0, x1, #64 // ucvtf/h-x-fixed
	fjcvtzs w2, d3 // fjcvtzs
	add v1.8b, v18.8b, v31.8b // add/v8b
	add v1.16b, v18.16b, v31.16b // add/v16b
	add v1.4h, v18.4h, v31.4h // add/v4h
	add v1.8h, v18.8h, v31.8h // add/v8h
	add v1.2s, v18.2s, v31.2s // add/v2s
	add v1.4s, v18.4s, v31.4s // add/v4s
	add v1.2d, v18.2d, v31.2d // add/v2d
	sub v1.8b, v18.8b, v31.8b // sub/v8b
	sub v1.16b, v18.16b, v31.16b // sub/v16b
	sub v1.4h, v18.4h, v31.4h // sub/v4h
	sub v1.8h, v18.8h, v31.8h // sub/v8h
	sub v1.2s, v18.2s, v31.2s // sub/v2s
	sub v1.4s, v18.4s, v31.4s // sub/v4s
	sub v1.2d, v18.2d, v31.2d // sub/v2d
	urhadd v1.8b, v18.8b, v31.8b // urhadd/v8b
	urhadd v1.16b, v18.16b, v31.16b // urhadd/v16b
	urhadd v1.4h, v18.4h, v31.4h // urhadd/v4h
	urhadd v1.8h, v18.8h, v31.8h // urhadd/v8h
	urhadd v1.2s, v18.2s, v31.2s // urhadd/v2s
	urhadd v1.4s, v18.4s, v31.4s // urhadd/v4s
	sabd v1.8b, v18.8b, v31.8b // sabd/v8b
	sabd v1.16b, v18.16b, v31.16b // sabd/v16b
	sabd v1.4h, v18.4h, v31.4h // sabd/v4h
	sabd v1.8h, v18.8h, v31.8h // sabd/v8h
	sabd v1.2s, v18.2s, v31.2s // sabd/v2s
	sabd v1.4s, v18.4s, v31.4s // sabd/v4s
	uabd v1.8b, v18.8b, v31.8b // uabd/v8b
	uabd v1.16b, v18.16b, v31.16b // uabd/v16b
	uabd v1.4h, v18.4h, v31.4h // uabd/v4h
	uabd v1.8h, v18.8h, v31.8h // uabd/v8h
	uabd v1.2s, v18.2s, v31.2s // uabd/v2s
	uabd v1.4s, v18.4s, v31.4s // uabd/v4s
	mul v1.8b, v18.8b, v31.8b // mul/v8b
	mul v1.16b, v18.16b, v31.16b // mul/v16b
	mul v1.4h, v18.4h, v31.4h // mul/v4h
	mul v1.8h, v18.8h, v31.8h // mul/v8h
	mul v1.2s, v18.2s, v31.2s // mul/v2s
	mul v1.4s, v18.4s, v31.4s // mul/v4s
	cmeq v1.8b, v18.8b, v31.8b // cmeq/v8b
	cmeq v1.16b, v18.16b, v31.16b // cmeq/v16b
	cmeq v1.4h, v18.4h, v31.4h // cmeq/v4h
	cmeq v1.8h, v18.8h, v31.8h // cmeq/v8h
	cmeq v1.2s, v18.2s, v31.2s // cmeq/v2s
	cmeq v1.4s, v18.4s, v31.4s // cmeq/v4s
	cmeq v1.2d, v18.2d, v31.2d // cmeq/v2d
	cmgt v1.8b, v18.8b, v31.8b // cmgt/v8b
	cmgt v1.16b, v18.16b, v31.16b // cmgt/v16b
	cmgt v1.4h, v18.4h, v31.4h // cmgt/v4h
	cmgt v1.8h, v18.8h, v31.8h // cmgt/v8h
	cmgt v1.2s, v18.2s, v31.2s // cmgt/v2s
	cmgt v1.4s, v18.4s, v31.4s // cmgt/v4s
	cmgt v1.2d, v18.2d, v31.2d // cmgt/v2d
	cmge v1.8b, v18.8b, v31.8b // cmge/v8b
	cmge v1.16b, v18.16b, v31.16b // cmge/v16b
	cmge v1.4h, v18.4h, v31.4h // cmge/v4h
	cmge v1.8h, v18.8h, v31.8h // cmge/v8h
	cmge v1.2s, v18.2s, v31.2s // cmge/v2s
	cmge v1.4s, v18.4s, v31.4s // cmge/v4s
	cmge v1.2d, v18.2d, v31.2d // cmge/v2d
	cmhi v1.8b, v18.8b, v31.8b // cmhi/v8b
	cmhi v1.16b, v18.16b, v31.16b // cmhi/v16b
	cmhi v1.4h, v18.4h, v31.4h // cmhi/v4h
	cmhi v1.8h, v18.8h, v31.8h // cmhi/v8h
	cmhi v1.2s, v18.2s, v31.2s // cmhi/v2s
	cmhi v1.4s, v18.4s, v31.4s // cmhi/v4s
	cmhi v1.2d, v18.2d, v31.2d // cmhi/v2d
	cmhs v1.8b, v18.8b, v31.8b // cmhs/v8b
	cmhs v1.16b, v18.16b, v31.16b // cmhs/v16b
	cmhs v1.4h, v18.4h, v31.4h // cmhs/v4h
	cmhs v1.8h, v18.8h, v31.8h // cmhs/v8h
	cmhs v1.2s, v18.2s, v31.2s // cmhs/v2s
	cmhs v1.4s, v18.4s, v31.4s // cmhs/v4s
	cmhs v1.2d, v18.2d, v31.2d // cmhs/v2d
	cmtst v1.8b, v18.8b, v31.8b // cmtst/v8b
	cmtst v1.16b, v18.16b, v31.16b // cmtst/v16b
	cmtst v1.4h, v18.4h, v31.4h // cmtst/v4h
	cmtst v1.8h, v18.8h, v31.8h // cmtst/v8h
	cmtst v1.2s, v18.2s, v31.2s // cmtst/v2s
	cmtst v1.4s, v18.4s, v31.4s // cmtst/v4s
	cmtst v1.2d, v18.2d, v31.2d // cmtst/v2d
	sshl v1.8b, v18.8b, v31.8b // sshl/v8b
	sshl v1.16b, v18.16b, v31.16b // sshl/v16b
	sshl v1.4h, v18.4h, v31.4h // sshl/v4h
	sshl v1.8h, v18.8h, v31.8h // sshl/v8h
	sshl v1.2s, v18.2s, v31.2s // sshl/v2s
	sshl v1.4s, v18.4s, v31.4s // sshl/v4s
	sshl v1.2d, v18.2d, v31.2d // sshl/v2d
	ushl v1.8b, v18.8b, v31.8b // ushl/v8b
	ushl v1.16b, v18.16b, v31.16b // ushl/v16b
	ushl v1.4h, v18.4h, v31.4h // ushl/v4h
	ushl v1.8h, v18.8h, v31.8h // ushl/v8h
	ushl v1.2s, v18.2s, v31.2s // ushl/v2s
	ushl v1.4s, v18.4s, v31.4s // ushl/v4s
	ushl v1.2d, v18.2d, v31.2d // ushl/v2d
	addp v1.8b, v18.8b, v31.8b // addp/v8b
	addp v1.16b, v18.16b, v31.16b // addp/v16b
	addp v1.4h, v18.4h, v31.4h // addp/v4h
	addp v1.8h, v18.8h, v31.8h // addp/v8h
	addp v1.2s, v18.2s, v31.2s // addp/v2s
	addp v1.4s, v18.4s, v31.4s // addp/v4s
	addp v1.2d, v18.2d, v31.2d // addp/v2d
	umaxp v1.8b, v18.8b, v31.8b // umaxp/v8b
	umaxp v1.16b, v18.16b, v31.16b // umaxp/v16b
	umaxp v1.4h, v18.4h, v31.4h // umaxp/v4h
	umaxp v1.8h, v18.8h, v31.8h // umaxp/v8h
	umaxp v1.2s, v18.2s, v31.2s // umaxp/v2s
	umaxp v1.4s, v18.4s, v31.4s // umaxp/v4s
	mla v1.8b, v18.8b, v31.8b // mla/v8b
	mla v1.16b, v18.16b, v31.16b // mla/v16b
	mla v1.4h, v18.4h, v31.4h // mla/v4h
	mla v1.8h, v18.8h, v31.8h // mla/v8h
	mla v1.2s, v18.2s, v31.2s // mla/v2s
	mla v1.4s, v18.4s, v31.4s // mla/v4s
	mls v1.8b, v18.8b, v31.8b // mls/v8b
	mls v1.16b, v18.16b, v31.16b // mls/v16b
	mls v1.4h, v18.4h, v31.4h // mls/v4h
	mls v1.8h, v18.8h, v31.8h // mls/v8h
	mls v1.2s, v18.2s, v31.2s // mls/v2s
	mls v1.4s, v18.4s, v31.4s // mls/v4s
	and v1.8b, v18.8b, v31.8b // and/v8b
	and v1.16b, v18.16b, v31.16b // and/v16b
	bic v1.8b, v18.8b, v31.8b // bic/v8b
	bic v1.16b, v18.16b, v31.16b // bic/v16b
	orr v1.8b, v18.8b, v31.8b // orr/v8b
	orr v1.16b, v18.16b, v31.16b // orr/v16b
	orn v1.8b, v18.8b, v31.8b // orn/v8b
	orn v1.16b, v18.16b, v31.16b // orn/v16b
	eor v1.8b, v18.8b, v31.8b // eor/v8b
	eor v1.16b, v18.16b, v31.16b // eor/v16b
	bsl v1.8b, v18.8b, v31.8b // bsl/v8b
	bsl v1.16b, v18.16b, v31.16b // bsl/v16b
	bit v1.8b, v18.8b, v31.8b // bit/v8b
	bit v1.16b, v18.16b, v31.16b // bit/v16b
	bif v1.8b, v18.8b, v31.8b // bif/v8b
	bif v1.16b, v18.16b, v31.16b // bif/v16b
	mov v1.8b, v18.8b // mov/v8b
	mov v1.16b, v18.16b // mov/v16b
	fadd v1.2s, v18.2s, v31.2s // fadd/v2s
	fadd v1.4s, v18.4s, v31.4s // fadd/v4s
	fadd v1.2d, v18.2d, v31.2d // fadd/v2d
	fsub v1.2s, v18.2s, v31.2s // fsub/v2s
	fsub v1.4s, v18.4s, v31.4s // fsub/v4s
	fsub v1.2d, v18.2d, v31.2d // fsub/v2d
	fmul v1.2s, v18.2s, v31.2s // fmul/v2s
	fmul v1.4s, v18.4s, v31.4s // fmul/v4s
	fmul v1.2d, v18.2d, v31.2d // fmul/v2d
	fdiv v1.2s, v18.2s, v31.2s // fdiv/v2s
	fdiv v1.4s, v18.4s, v31.4s // fdiv/v4s
	fdiv v1.2d, v18.2d, v31.2d // fdiv/v2d
	fcmeq v1.2s, v18.2s, v31.2s // fcmeq/v2s
	fcmeq v1.4s, v18.4s, v31.4s // fcmeq/v4s
	fcmeq v1.2d, v18.2d, v31.2d // fcmeq/v2d
	fcmge v1.2s, v18.2s, v31.2s // fcmge/v2s
	fcmge v1.4s, v18.4s, v31.4s // fcmge/v4s
	fcmge v1.2d, v18.2d, v31.2d // fcmge/v2d
	fcmgt v1.2s, v18.2s, v31.2s // fcmgt/v2s
	fcmgt v1.4s, v18.4s, v31.4s // fcmgt/v4s
	fcmgt v1.2d, v18.2d, v31.2d // fcmgt/v2d
	fmla v1.2s, v18.2s, v31.2s // fmla/v2s
	fmla v1.4s, v18.4s, v31.4s // fmla/v4s
	fmla v1.2d, v18.2d, v31.2d // fmla/v2d
	fmls v1.2s, v18.2s, v31.2s // fmls/v2s
	fmls v1.4s, v18.4s, v31.4s // fmls/v4s
	fmls v1.2d, v18.2d, v31.2d // fmls/v2d
	fmaxnm v1.2s, v18.2s, v31.2s // fmaxnm/v2s
	fmaxnm v1.4s, v18.4s, v31.4s // fmaxnm/v4s
	fmaxnm v1.2d, v18.2d, v31.2d // fmaxnm/v2d
	fminnm v1.2s, v18.2s, v31.2s // fminnm/v2s
	fminnm v1.4s, v18.4s, v31.4s // fminnm/v4s
	fminnm v1.2d, v18.2d, v31.2d // fminnm/v2d
	faddp v1.2s, v18.2s, v31.2s // faddp/v2s
	faddp v1.4s, v18.4s, v31.4s // faddp/v4s
	faddp v1.2d, v18.2d, v31.2d // faddp/v2d
	neg v1.8b, v18.8b // neg/v8b
	neg v1.16b, v18.16b // neg/v16b
	neg v1.4h, v18.4h // neg/v4h
	neg v1.8h, v18.8h // neg/v8h
	neg v1.2s, v18.2s // neg/v2s
	neg v1.4s, v18.4s // neg/v4s
	neg v1.2d, v18.2d // neg/v2d
	abs v1.8b, v18.8b // abs/v8b
	abs v1.16b, v18.16b // abs/v16b
	abs v1.4h, v18.4h // abs/v4h
	abs v1.8h, v18.8h // abs/v8h
	abs v1.2s, v18.2s // abs/v2s
	abs v1.4s, v18.4s // abs/v4s
	abs v1.2d, v18.2d // abs/v2d
	cmgt v1.8b, v18.8b, #0 // cmgt/v8b-zero
	cmgt v1.16b, v18.16b, #0 // cmgt/v16b-zero
	cmgt v1.4h, v18.4h, #0 // cmgt/v4h-zero
	cmgt v1.8h, v18.8h, #0 // cmgt/v8h-zero
	cmgt v1.2s, v18.2s, #0 // cmgt/v2s-zero
	cmgt v1.4s, v18.4s, #0 // cmgt/v4s-zero
	cmgt v1.2d, v18.2d, #0 // cmgt/v2d-zero
	cmeq v1.8b, v18.8b, #0 // cmeq/v8b-zero
	cmeq v1.16b, v18.16b, #0 // cmeq/v16b-zero
	cmeq v1.4h, v18.4h, #0 // cmeq/v4h-zero
	cmeq v1.8h, v18.8h, #0 // cmeq/v8h-zero
	cmeq v1.2s, v18.2s, #0 // cmeq/v2s-zero
	cmeq v1.4s, v18.4s, #0 // cmeq/v4s-zero
	cmeq v1.2d, v18.2d, #0 // cmeq/v2d-zero
	cmlt v1.8b, v18.8b, #0 // cmlt/v8b-zero
	cmlt v1.16b, v18.16b, #0 // cmlt/v16b-zero
	cmlt v1.4h, v18.4h, #0 // cmlt/v4h-zero
	cmlt v1.8h, v18.8h, #0 // cmlt/v8h-zero
	cmlt v1.2s, v18.2s, #0 // cmlt/v2s-zero
	cmlt v1.4s, v18.4s, #0 // cmlt/v4s-zero
	cmlt v1.2d, v18.2d, #0 // cmlt/v2d-zero
	cmge v1.8b, v18.8b, #0 // cmge/v8b-zero
	cmge v1.16b, v18.16b, #0 // cmge/v16b-zero
	cmge v1.4h, v18.4h, #0 // cmge/v4h-zero
	cmge v1.8h, v18.8h, #0 // cmge/v8h-zero
	cmge v1.2s, v18.2s, #0 // cmge/v2s-zero
	cmge v1.4s, v18.4s, #0 // cmge/v4s-zero
	cmge v1.2d, v18.2d, #0 // cmge/v2d-zero
	cmle v1.8b, v18.8b, #0 // cmle/v8b-zero
	cmle v1.16b, v18.16b, #0 // cmle/v16b-zero
	cmle v1.4h, v18.4h, #0 // cmle/v4h-zero
	cmle v1.8h, v18.8h, #0 // cmle/v8h-zero
	cmle v1.2s, v18.2s, #0 // cmle/v2s-zero
	cmle v1.4s, v18.4s, #0 // cmle/v4s-zero
	cmle v1.2d, v18.2d, #0 // cmle/v2d-zero
	not v1.8b, v18.8b // not/v8b
	not v1.16b, v18.16b // not/v16b
	fneg v1.2s, v18.2s // fneg/v2s
	fneg v1.4s, v18.4s // fneg/v4s
	fneg v1.2d, v18.2d // fneg/v2d
	fabs v1.2s, v18.2s // fabs/v2s
	fabs v1.4s, v18.4s // fabs/v4s
	fabs v1.2d, v18.2d // fabs/v2d
	fsqrt v1.2s, v18.2s // fsqrt/v2s
	fsqrt v1.4s, v18.4s // fsqrt/v4s
	fsqrt v1.2d, v18.2d // fsqrt/v2d
	scvtf v1.2s, v18.2s // scvtf/v2s
	scvtf v1.4s, v18.4s // scvtf/v4s
	scvtf v1.2d, v18.2d // scvtf/v2d
	ucvtf v1.2s, v18.2s // ucvtf/v2s
	ucvtf v1.4s, v18.4s // ucvtf/v4s
	ucvtf v1.2d, v18.2d // ucvtf/v2d
	fcvtzs v1.2s, v18.2s // fcvtzs/v2s
	fcvtzs v1.4s, v18.4s // fcvtzs/v4s
	fcvtzs v1.2d, v18.2d // fcvtzs/v2d
	fcvtzu v1.2s, v18.2s // fcvtzu/v2s
	fcvtzu v1.4s, v18.4s // fcvtzu/v4s
	fcvtzu v1.2d, v18.2d // fcvtzu/v2d
	fcmeq v1.2s, v18.2s, #0.0 // fcmeq/v2s-zero
	fcmeq v1.4s, v18.4s, #0.0 // fcmeq/v4s-zero
	fcmeq v1.2d, v18.2d, #0.0 // fcmeq/v2d-zero
	fcmgt v1.2s, v18.2s, #0.0 // fcmgt/v2s-zero
	fcmgt v1.4s, v18.4s, #0.0 // fcmgt/v4s-zero
	fcmgt v1.2d, v18.2d, #0.0 // fcmgt/v2d-zero
	fcmge v1.2s, v18.2s, #0.0 // fcmge/v2s-zero
	fcmge v1.4s, v18.4s, #0.0 // fcmge/v4s-zero
	fcmge v1.2d, v18.2d, #0.0 // fcmge/v2d-zero
	fcmle v1.2s, v18.2s, #0.0 // fcmle/v2s-zero
	fcmle v1.4s, v18.4s, #0.0 // fcmle/v4s-zero
	fcmle v1.2d, v18.2d, #0.0 // fcmle/v2d-zero
	fcmlt v1.2s, v18.2s, #0.0 // fcmlt/v2s-zero
	fcmlt v1.4s, v18.4s, #0.0 // fcmlt/v4s-zero
	fcmlt v1.2d, v18.2d, #0.0 // fcmlt/v2d-zero
	fcvtl v1.2d, v18.2s // fcvtl/v2d-v2s
	fcvtl2 v1.2d, v18.4s // fcvtl2/v2d-v4s
	fcvtn v1.2s, v18.2d // fcvtn/v2s-v2d
	fcvtn2 v1.4s, v18.2d // fcvtn2/v4s-v2d
	xtn v1.8b, v18.8h // xtn/v8b-v8h
	xtn v1.4h, v18.4s // xtn/v4h-v4s
	xtn v1.2s, v18.2d // xtn/v2s-v2d
	xtn2 v1.16b, v18.8h // xtn2/v16b-v8h
	xtn2 v1.8h, v18.4s // xtn2/v8h-v4s
	xtn2 v1.4s, v18.2d // xtn2/v4s-v2d
	ushll v1.8h, v18.8b, #7 // ushll/v8h-v8b
	ushll v1.4s, v18.4h, #10 // ushll/v4s-v4h
	ushll v1.2d, v18.2s, #23 // ushll/v2d-v2s
	ushll2 v1.8h, v18.16b, #7 // ushll2/v8h-v16b
	ushll2 v1.4s, v18.8h, #10 // ushll2/v4s-v8h
	ushll2 v1.2d, v18.4s, #23 // ushll2/v2d-v4s
	sshll v1.8h, v18.8b, #7 // sshll/v8h-v8b
	sshll v1.4s, v18.4h, #10 // sshll/v4s-v4h
	sshll v1.2d, v18.2s, #23 // sshll/v2d-v2s
	sshll2 v1.8h, v18.16b, #7 // sshll2/v8h-v16b
	sshll2 v1.4s, v18.8h, #10 // sshll2/v4s-v8h
	sshll2 v1.2d, v18.4s, #23 // sshll2/v2d-v4s
	uxtl v1.8h, v18.8b // uxtl/v8h-v8b
	uxtl v1.4s, v18.4h // uxtl/v4s-v4h
	uxtl v1.2d, v18.2s // uxtl/v2d-v2s
	uxtl2 v1.8h, v18.16b // uxtl2/v8h-v16b
	uxtl2 v1.4s, v18.8h // uxtl2/v4s-v8h
	uxtl2 v1.2d, v18.4s // uxtl2/v2d-v4s
	sxtl v1.8h, v18.8b // sxtl/v8h-v8b
	sxtl v1.4s, v18.4h // sxtl/v4s-v4h
	sxtl v1.2d, v18.2s // sxtl/v2d-v2s
	sxtl2 v1.8h, v18.16b // sxtl2/v8h-v16b
	sxtl2 v1.4s, v18.8h // sxtl2/v4s-v8h
	sxtl2 v1.2d, v18.4s // sxtl2/v2d-v4s
	shl v1.8b, v18.8b, #5 // shl/v8b
	shl v1.16b, v18.16b, #5 // shl/v16b
	shl v1.4h, v18.4h, #13 // shl/v4h
	shl v1.8h, v18.8h, #13 // shl/v8h
	shl v1.2s, v18.2s, #29 // shl/v2s
	shl v1.4s, v18.4s, #29 // shl/v4s
	shl v1.2d, v18.2d, #61 // shl/v2d
	sshr v1.8b, v18.8b, #6 // sshr/v8b
	sshr v1.16b, v18.16b, #6 // sshr/v16b
	sshr v1.4h, v18.4h, #14 // sshr/v4h
	sshr v1.8h, v18.8h, #14 // sshr/v8h
	sshr v1.2s, v18.2s, #30 // sshr/v2s
	sshr v1.4s, v18.4s, #30 // sshr/v4s
	sshr v1.2d, v18.2d, #62 // sshr/v2d
	ushr v1.8b, v18.8b, #6 // ushr/v8b
	ushr v1.16b, v18.16b, #6 // ushr/v16b
	ushr v1.4h, v18.4h, #14 // ushr/v4h
	ushr v1.8h, v18.8h, #14 // ushr/v8h
	ushr v1.2s, v18.2s, #30 // ushr/v2s
	ushr v1.4s, v18.4s, #30 // ushr/v4s
	ushr v1.2d, v18.2d, #62 // ushr/v2d
	dup v1.8b, v18.b[15] // dup/v8b-element
	dup v1.8b, w18 // dup/v8b-general
	dup v1.16b, v18.b[15] // dup/v16b-element
	dup v1.16b, w18 // dup/v16b-general
	dup v1.4h, v18.h[7] // dup/v4h-element
	dup v1.4h, w18 // dup/v4h-general
	dup v1.8h, v18.h[7] // dup/v8h-element
	dup v1.8h, w18 // dup/v8h-general
	dup v1.2s, v18.s[3] // dup/v2s-element
	dup v1.2s, w18 // dup/v2s-general
	dup v1.4s, v18.s[3] // dup/v4s-element
	dup v1.4s, w18 // dup/v4s-general
	dup v1.2d, v18.d[1] // dup/v2d-element
	dup v1.2d, x18 // dup/v2d-general
	dup b1, v18.b[15] // dup/b-element
	ins v1.b[15], w18 // ins/b-general
	ins v1.b[15], v18.b[14] // ins/b-element
	umov w1, v18.b[15] // umov/w-b
	dup h1, v18.h[7] // dup/h-element
	ins v1.h[7], w18 // ins/h-general
	ins v1.h[7], v18.h[6] // ins/h-element
	umov w1, v18.h[7] // umov/w-h
	dup s1, v18.s[3] // dup/s-element
	ins v1.s[3], w18 // ins/s-general
	ins v1.s[3], v18.s[2] // ins/s-element
	umov w1, v18.s[3] // umov/w-s
	dup d1, v18.d[1] // dup/d-element
	ins v1.d[1], x18 // ins/d-general
	ins v1.d[1], v18.d[0] // ins/d-element
	umov x1, v18.d[1] // umov/x-d
	uaddlp v1.8h, v18.16b // uaddlp/v8h
	uaddlp v1.4s, v18.8h // uaddlp/v4s
	addv b1, v18.8b // addv/b-v8b
	addv b1, v18.16b // addv/b-v16b
	addv h1, v18.4h // addv/h-v4h
	addv h1, v18.8h // addv/h-v8h
	addv s1, v18.4s // addv/s-v4s
	addp d1, v18.2d // addp/d-v2d
	faddp s1, v18.2s // faddp/s-v2s
	faddp d1, v18.2d // faddp/d-v2d
	movi v1.8b, #0xa5 // movi/v8b
	movi v1.16b, #0xa5 // movi/v16b
	movi v1.4h, #0xa5 // movi/v4h
	movi v1.8h, #0xa5 // movi/v8h
	movi v1.2s, #0xa5 // movi/v2s
	movi v1.4s, #0xa5 // movi/v4s
	fmov v1.2s, #-1.5 // fmov/v2s-immediate
	fmov v1.4s, #-1.5 // fmov/v4s-immediate
	fmov v1.2d, #-1.5 // fmov/v2d-immediate
	ld1 {v1.8b}, [x18] // ld1/v8b
	st1 {v1.8b}, [x18] // st1/v8b
	ld1 {v1.16b}, [x18] // ld1/v16b
	st1 {v1.16b}, [x18] // st1/v16b
	ld1 {v1.4h}, [x18] // ld1/v4h
	st1 {v1.4h}, [x18] // st1/v4h
	ld1 {v1.8h}, [x18] // ld1/v8h
	st1 {v1.8h}, [x18] // st1/v8h
	ld1 {v1.2s}, [x18] // ld1/v2s
	st1 {v1.2s}, [x18] // st1/v2s
	ld1 {v1.4s}, [x18] // ld1/v4s
	st1 {v1.4s}, [x18] // st1/v4s
	ld1 {v1.1d}, [x18] // ld1/v1d
	st1 {v1.1d}, [x18] // st1/v1d
	ld1 {v1.2d}, [x18] // ld1/v2d
	st1 {v1.2d}, [x18] // st1/v2d
	fmul v1.2s, v18.2s, v31.s[1] // fmul/v2s-element
	fmul v1.4s, v18.4s, v31.s[3] // fmul/v4s-element
	fmul v1.2d, v18.2d, v31.d[1] // fmul/v2d-element
	fmla v1.2s, v18.2s, v31.s[1] // fmla/v2s-element
	fmla v1.4s, v18.4s, v31.s[3] // fmla/v4s-element
	fmla v1.2d, v18.2d, v31.d[1] // fmla/v2d-element
	fmls v1.2s, v18.2s, v31.s[1] // fmls/v2s-element
	fmls v1.4s, v18.4s, v31.s[3] // fmls/v4s-element
	fmls v1.2d, v18.2d, v31.d[1] // fmls/v2d-element
	ld1r {v1.8b}, [x18] // ld1r/v8b
	ld1r {v1.16b}, [x18] // ld1r/v16b
	ld1r {v1.4h}, [x18] // ld1r/v4h
	ld1r {v1.8h}, [x18] // ld1r/v8h
	ld1r {v1.2s}, [x18] // ld1r/v2s
	ld1r {v1.4s}, [x18] // ld1r/v4s
	ld1r {v1.1d}, [x18] // ld1r/v1d
	ld1r {v1.2d}, [x18] // ld1r/v2d
	st1 {v1.b}[15], [x18] // st1/lane_b
	st1 {v1.h}[7], [x18] // st1/lane_h
	st1 {v1.s}[3], [x18] // st1/lane_s
	st1 {v1.d}[1], [x18] // st1/lane_d
	uminv b1, v18.8b // uminv/b-v8b
	uminv b1, v18.16b // uminv/b-v16b
	uminv h1, v18.4h // uminv/h-v4h
	uminv h1, v18.8h // uminv/h-v8h
	uminv s1, v18.4s // uminv/s-v4s
	umaxv b1, v18.8b // umaxv/b-v8b
	umaxv b1, v18.16b // umaxv/b-v16b
	umaxv h1, v18.4h // umaxv/h-v4h
	umaxv h1, v18.8h // umaxv/h-v8h
	umaxv s1, v18.4s // umaxv/s-v4s
	sminv b1, v18.8b // sminv/b-v8b
	sminv b1, v18.16b // sminv/b-v16b
	sminv h1, v18.4h // sminv/h-v4h
	sminv h1, v18.8h // sminv/h-v8h
	sminv s1, v18.4s // sminv/s-v4s
	smaxv b1, v18.8b // smaxv/b-v8b
	smaxv b1, v18.16b // smaxv/b-v16b
	smaxv h1, v18.4h // smaxv/h-v4h
	smaxv h1, v18.8h // smaxv/h-v8h
	smaxv s1, v18.4s // smaxv/s-v4s
	uminp v1.2s, v18.2s, v31.2s // uminp/v2s
	sminp v1.2s, v18.2s, v31.2s // sminp/v2s
	smaxp v1.2s, v18.2s, v31.2s // smaxp/v2s

	// Structure, permute, indexed and saturating SIMD.
	st1 {v3.8b}, [sp], #8 // st1/v8b-post
	st1 {v3.16b}, [sp], #16 // st1/v16b-post
	st1 {v3.4h}, [sp], #8 // st1/v4h-post
	st1 {v3.8h}, [sp], #16 // st1/v8h-post
	st1 {v3.2s}, [sp], #8 // st1/v2s-post
	st1 {v3.4s}, [sp], #16 // st1/v4s-post
	st1 {v3.1d}, [sp], #8 // st1/v1d-post
	st1 {v3.2d}, [sp], #16 // st1/v2d-post
	st1 {v3.8b, v4.8b}, [x20] // st1/v8b-2
	st1 {v3.8b, v4.8b}, [sp], #16 // st1/v8b-2-post
	st1 {v3.16b, v4.16b}, [x20] // st1/v16b-2
	st1 {v3.16b, v4.16b}, [sp], #32 // st1/v16b-2-post
	st1 {v3.4h, v4.4h}, [x20] // st1/v4h-2
	st1 {v3.4h, v4.4h}, [sp], #16 // st1/v4h-2-post
	st1 {v3.8h, v4.8h}, [x20] // st1/v8h-2
	st1 {v3.8h, v4.8h}, [sp], #32 // st1/v8h-2-post
	st1 {v3.2s, v4.2s}, [x20] // st1/v2s-2
	st1 {v3.2s, v4.2s}, [sp], #16 // st1/v2s-2-post
	st1 {v3.4s, v4.4s}, [x20] // st1/v4s-2
	st1 {v3.4s, v4.4s}, [sp], #32 // st1/v4s-2-post
	st1 {v3.1d, v4.1d}, [x20] // st1/v1d-2
	st1 {v3.1d, v4.1d}, [sp], #16 // st1/v1d-2-post
	st1 {v3.2d, v4.2d}, [x20] // st1/v2d-2
	st1 {v3.2d, v4.2d}, [sp], #32 // st1/v2d-2-post
	st1 {v3.8b, v4.8b, v5.8b}, [x20] // st1/v8b-3
	st1 {v3.8b, v4.8b, v5.8b}, [sp], #24 // st1/v8b-3-post
	st1 {v3.16b, v4.16b, v5.16b}, [x20] // st1/v16b-3
	st1 {v3.16b, v4.16b, v5.16b}, [sp], #48 // st1/v16b-3-post
	st1 {v3.4h, v4.4h, v5.4h}, [x20] // st1/v4h-3
	st1 {v3.4h, v4.4h, v5.4h}, [sp], #24 // st1/v4h-3-post
	st1 {v3.8h, v4.8h, v5.8h}, [x20] // st1/v8h-3
	st1 {v3.8h, v4.8h, v5.8h}, [sp], #48 // st1/v8h-3-post
	st1 {v3.2s, v4.2s, v5.2s}, [x20] // st1/v2s-3
	st1 {v3.2s, v4.2s, v5.2s}, [sp], #24 // st1/v2s-3-post
	st1 {v3.4s, v4.4s, v5.4s}, [x20] // st1/v4s-3
	st1 {v3.4s, v4.4s, v5.4s}, [sp], #48 // st1/v4s-3-post
	st1 {v3.1d, v4.1d, v5.1d}, [x20] // st1/v1d-3
	st1 {v3.1d, v4.1d, v5.1d}, [sp], #24 // st1/v1d-3-post
	st1 {v3.2d, v4.2d, v5.2d}, [x20] // st1/v2d-3
	st1 {v3.2d, v4.2d, v5.2d}, [sp], #48 // st1/v2d-3-post
	st1 {v3.8b, v4.8b, v5.8b, v6.8b}, [x20] // st1/v8b-4
	st1 {v3.8b, v4.8b, v5.8b, v6.8b}, [sp], #32 // st1/v8b-4-post
	st1 {v3.16b, v4.16b, v5.16b, v6.16b}, [x20] // st1/v16b-4
	st1 {v3.16b, v4.16b, v5.16b, v6.16b}, [sp], #64 // st1/v16b-4-post
	st1 {v3.4h, v4.4h, v5.4h, v6.4h}, [x20] // st1/v4h-4
	st1 {v3.4h, v4.4h, v5.4h, v6.4h}, [sp], #32 // st1/v4h-4-post
	st1 {v3.8h, v4.8h, v5.8h, v6.8h}, [x20] // st1/v8h-4
	st1 {v3.8h, v4.8h, v5.8h, v6.8h}, [sp], #64 // st1/v8h-4-post
	st1 {v3.2s, v4.2s, v5.2s, v6.2s}, [x20] // st1/v2s-4
	st1 {v3.2s, v4.2s, v5.2s, v6.2s}, [sp], #32 // st1/v2s-4-post
	st1 {v3.4s, v4.4s, v5.4s, v6.4s}, [x20] // st1/v4s-4
	st1 {v3.4s, v4.4s, v5.4s, v6.4s}, [sp], #64 // st1/v4s-4-post
	st1 {v3.1d, v4.1d, v5.1d, v6.1d}, [x20] // st1/v1d-4
	st1 {v3.1d, v4.1d, v5.1d, v6.1d}, [sp], #32 // st1/v1d-4-post
	st1 {v3.2d, v4.2d, v5.2d, v6.2d}, [x20] // st1/v2d-4
	st1 {v3.2d, v4.2d, v5.2d, v6.2d}, [sp], #64 // st1/v2d-4-post
	st1 {v3.b}[0], [sp], #1 // st1/lane_b-post
	st1 {v3.h}[0], [sp], #2 // st1/lane_h-post
	st1 {v3.s}[0], [sp], #4 // st1/lane_s-post
	st1 {v3.d}[0], [sp], #8 // st1/lane_d-post
	ld1 {v3.8b}, [sp], #8 // ld1/v8b-post
	ld1 {v3.16b}, [sp], #16 // ld1/v16b-post
	ld1 {v3.4h}, [sp], #8 // ld1/v4h-post
	ld1 {v3.8h}, [sp], #16 // ld1/v8h-post
	ld1 {v3.2s}, [sp], #8 // ld1/v2s-post
	ld1 {v3.4s}, [sp], #16 // ld1/v4s-post
	ld1 {v3.1d}, [sp], #8 // ld1/v1d-post
	ld1 {v3.2d}, [sp], #16 // ld1/v2d-post
	ld1 {v3.8b, v4.8b}, [x20] // ld1/v8b-2
	ld1 {v3.8b, v4.8b}, [sp], #16 // ld1/v8b-2-post
	ld1 {v3.16b, v4.16b}, [x20] // ld1/v16b-2
	ld1 {v3.16b, v4.16b}, [sp], #32 // ld1/v16b-2-post
	ld1 {v3.4h, v4.4h}, [x20] // ld1/v4h-2
	ld1 {v3.4h, v4.4h}, [sp], #16 // ld1/v4h-2-post
	ld1 {v3.8h, v4.8h}, [x20] // ld1/v8h-2
	ld1 {v3.8h, v4.8h}, [sp], #32 // ld1/v8h-2-post
	ld1 {v3.2s, v4.2s}, [x20] // ld1/v2s-2
	ld1 {v3.2s, v4.2s}, [sp], #16 // ld1/v2s-2-post
	ld1 {v3.4s, v4.4s}, [x20] // ld1/v4s-2
	ld1 {v3.4s, v4.4s}, [sp], #32 // ld1/v4s-2-post
	ld1 {v3.1d, v4.1d}, [x20] // ld1/v1d-2
	ld1 {v3.1d, v4.1d}, [sp], #16 // ld1/v1d-2-post
	ld1 {v3.2d, v4.2d}, [x20] // ld1/v2d-2
	ld1 {v3.2d, v4.2d}, [sp], #32 // ld1/v2d-2-post
	ld1 {v3.8b, v4.8b, v5.8b}, [x20] // ld1/v8b-3
	ld1 {v3.8b, v4.8b, v5.8b}, [sp], #24 // ld1/v8b-3-post
	ld1 {v3.16b, v4.16b, v5.16b}, [x20] // ld1/v16b-3
	ld1 {v3.16b, v4.16b, v5.16b}, [sp], #48 // ld1/v16b-3-post
	ld1 {v3.4h, v4.4h, v5.4h}, [x20] // ld1/v4h-3
	ld1 {v3.4h, v4.4h, v5.4h}, [sp], #24 // ld1/v4h-3-post
	ld1 {v3.8h, v4.8h, v5.8h}, [x20] // ld1/v8h-3
	ld1 {v3.8h, v4.8h, v5.8h}, [sp], #48 // ld1/v8h-3-post
	ld1 {v3.2s, v4.2s, v5.2s}, [x20] // ld1/v2s-3
	ld1 {v3.2s, v4.2s, v5.2s}, [sp], #24 // ld1/v2s-3-post
	ld1 {v3.4s, v4.4s, v5.4s}, [x20] // ld1/v4s-3
	ld1 {v3.4s, v4.4s, v5.4s}, [sp], #48 // ld1/v4s-3-post
	ld1 {v3.1d, v4.1d, v5.1d}, [x20] // ld1/v1d-3
	ld1 {v3.1d, v4.1d, v5.1d}, [sp], #24 // ld1/v1d-3-post
	ld1 {v3.2d, v4.2d, v5.2d}, [x20] // ld1/v2d-3
	ld1 {v3.2d, v4.2d, v5.2d}, [sp], #48 // ld1/v2d-3-post
	ld1 {v3.8b, v4.8b, v5.8b, v6.8b}, [x20] // ld1/v8b-4
	ld1 {v3.8b, v4.8b, v5.8b, v6.8b}, [sp], #32 // ld1/v8b-4-post
	ld1 {v3.16b, v4.16b, v5.16b, v6.16b}, [x20] // ld1/v16b-4
	ld1 {v3.16b, v4.16b, v5.16b, v6.16b}, [sp], #64 // ld1/v16b-4-post
	ld1 {v3.4h, v4.4h, v5.4h, v6.4h}, [x20] // ld1/v4h-4
	ld1 {v3.4h, v4.4h, v5.4h, v6.4h}, [sp], #32 // ld1/v4h-4-post
	ld1 {v3.8h, v4.8h, v5.8h, v6.8h}, [x20] // ld1/v8h-4
	ld1 {v3.8h, v4.8h, v5.8h, v6.8h}, [sp], #64 // ld1/v8h-4-post
	ld1 {v3.2s, v4.2s, v5.2s, v6.2s}, [x20] // ld1/v2s-4
	ld1 {v3.2s, v4.2s, v5.2s, v6.2s}, [sp], #32 // ld1/v2s-4-post
	ld1 {v3.4s, v4.4s, v5.4s, v6.4s}, [x20] // ld1/v4s-4
	ld1 {v3.4s, v4.4s, v5.4s, v6.4s}, [sp], #64 // ld1/v4s-4-post
	ld1 {v3.1d, v4.1d, v5.1d, v6.1d}, [x20] // ld1/v1d-4
	ld1 {v3.1d, v4.1d, v5.1d, v6.1d}, [sp], #32 // ld1/v1d-4-post
	ld1 {v3.2d, v4.2d, v5.2d, v6.2d}, [x20] // ld1/v2d-4
	ld1 {v3.2d, v4.2d, v5.2d, v6.2d}, [sp], #64 // ld1/v2d-4-post
	ld1 {v3.b}[0], [x20] // ld1/lane_b
	ld1 {v3.b}[0], [sp], #1 // ld1/lane_b-post
	ld1 {v3.h}[0], [x20] // ld1/lane_h
	ld1 {v3.h}[0], [sp], #2 // ld1/lane_h-post
	ld1 {v3.s}[0], [x20] // ld1/lane_s
	ld1 {v3.s}[0], [sp], #4 // ld1/lane_s-post
	ld1 {v3.d}[0], [x20] // ld1/lane_d
	ld1 {v3.d}[0], [sp], #8 // ld1/lane_d-post
	ld1r {v3.8b}, [sp], #1 // ld1r/v8b-post
	ld1r {v3.16b}, [sp], #1 // ld1r/v16b-post
	ld1r {v3.4h}, [sp], #2 // ld1r/v4h-post
	ld1r {v3.8h}, [sp], #2 // ld1r/v8h-post
	ld1r {v3.2s}, [sp], #4 // ld1r/v2s-post
	ld1r {v3.4s}, [sp], #4 // ld1r/v4s-post
	ld1r {v3.1d}, [sp], #8 // ld1r/v1d-post
	ld1r {v3.2d}, [sp], #8 // ld1r/v2d-post
	st2 {v3.8b, v4.8b}, [x20] // st2/v8b
	st2 {v3.8b, v4.8b}, [sp], #16 // st2/v8b-post
	st2 {v3.16b, v4.16b}, [x20] // st2/v16b
	st2 {v3.16b, v4.16b}, [sp], #32 // st2/v16b-post
	st2 {v3.4h, v4.4h}, [x20] // st2/v4h
	st2 {v3.4h, v4.4h}, [sp], #16 // st2/v4h-post
	st2 {v3.8h, v4.8h}, [x20] // st2/v8h
	st2 {v3.8h, v4.8h}, [sp], #32 // st2/v8h-post
	st2 {v3.2s, v4.2s}, [x20] // st2/v2s
	st2 {v3.2s, v4.2s}, [sp], #16 // st2/v2s-post
	st2 {v3.4s, v4.4s}, [x20] // st2/v4s
	st2 {v3.4s, v4.4s}, [sp], #32 // st2/v4s-post
	st2 {v3.2d, v4.2d}, [x20] // st2/v2d
	st2 {v3.2d, v4.2d}, [sp], #32 // st2/v2d-post
	st2 {v3.b, v4.b}[0], [x20] // st2/lane_b
	st2 {v3.b, v4.b}[0], [sp], #2 // st2/lane_b-post
	st2 {v3.h, v4.h}[0], [x20] // st2/lane_h
	st2 {v3.h, v4.h}[0], [sp], #4 // st2/lane_h-post
	st2 {v3.s, v4.s}[0], [x20] // st2/lane_s
	st2 {v3.s, v4.s}[0], [sp], #8 // st2/lane_s-post
	st2 {v3.d, v4.d}[0], [x20] // st2/lane_d
	st2 {v3.d, v4.d}[0], [sp], #16 // st2/lane_d-post
	ld2 {v3.8b, v4.8b}, [x20] // ld2/v8b
	ld2 {v3.8b, v4.8b}, [sp], #16 // ld2/v8b-post
	ld2 {v3.16b, v4.16b}, [x20] // ld2/v16b
	ld2 {v3.16b, v4.16b}, [sp], #32 // ld2/v16b-post
	ld2 {v3.4h, v4.4h}, [x20] // ld2/v4h
	ld2 {v3.4h, v4.4h}, [sp], #16 // ld2/v4h-post
	ld2 {v3.8h, v4.8h}, [x20] // ld2/v8h
	ld2 {v3.8h, v4.8h}, [sp], #32 // ld2/v8h-post
	ld2 {v3.2s, v4.2s}, [x20] // ld2/v2s
	ld2 {v3.2s, v4.2s}, [sp], #16 // ld2/v2s-post
	ld2 {v3.4s, v4.4s}, [x20] // ld2/v4s
	ld2 {v3.4s, v4.4s}, [sp], #32 // ld2/v4s-post
	ld2 {v3.2d, v4.2d}, [x20] // ld2/v2d
	ld2 {v3.2d, v4.2d}, [sp], #32 // ld2/v2d-post
	ld2 {v3.b, v4.b}[0], [x20] // ld2/lane_b
	ld2 {v3.b, v4.b}[0], [sp], #2 // ld2/lane_b-post
	ld2 {v3.h, v4.h}[0], [x20] // ld2/lane_h
	ld2 {v3.h, v4.h}[0], [sp], #4 // ld2/lane_h-post
	ld2 {v3.s, v4.s}[0], [x20] // ld2/lane_s
	ld2 {v3.s, v4.s}[0], [sp], #8 // ld2/lane_s-post
	ld2 {v3.d, v4.d}[0], [x20] // ld2/lane_d
	ld2 {v3.d, v4.d}[0], [sp], #16 // ld2/lane_d-post
	ld2r {v3.8b, v4.8b}, [x20] // ld2r/v8b
	ld2r {v3.8b, v4.8b}, [sp], #2 // ld2r/v8b-post
	ld2r {v3.16b, v4.16b}, [x20] // ld2r/v16b
	ld2r {v3.16b, v4.16b}, [sp], #2 // ld2r/v16b-post
	ld2r {v3.4h, v4.4h}, [x20] // ld2r/v4h
	ld2r {v3.4h, v4.4h}, [sp], #4 // ld2r/v4h-post
	ld2r {v3.8h, v4.8h}, [x20] // ld2r/v8h
	ld2r {v3.8h, v4.8h}, [sp], #4 // ld2r/v8h-post
	ld2r {v3.2s, v4.2s}, [x20] // ld2r/v2s
	ld2r {v3.2s, v4.2s}, [sp], #8 // ld2r/v2s-post
	ld2r {v3.4s, v4.4s}, [x20] // ld2r/v4s
	ld2r {v3.4s, v4.4s}, [sp], #8 // ld2r/v4s-post
	ld2r {v3.1d, v4.1d}, [x20] // ld2r/v1d
	ld2r {v3.1d, v4.1d}, [sp], #16 // ld2r/v1d-post
	ld2r {v3.2d, v4.2d}, [x20] // ld2r/v2d
	ld2r {v3.2d, v4.2d}, [sp], #16 // ld2r/v2d-post
	st3 {v3.8b, v4.8b, v5.8b}, [x20] // st3/v8b
	st3 {v3.8b, v4.8b, v5.8b}, [sp], #24 // st3/v8b-post
	st3 {v3.16b, v4.16b, v5.16b}, [x20] // st3/v16b
	st3 {v3.16b, v4.16b, v5.16b}, [sp], #48 // st3/v16b-post
	st3 {v3.4h, v4.4h, v5.4h}, [x20] // st3/v4h
	st3 {v3.4h, v4.4h, v5.4h}, [sp], #24 // st3/v4h-post
	st3 {v3.8h, v4.8h, v5.8h}, [x20] // st3/v8h
	st3 {v3.8h, v4.8h, v5.8h}, [sp], #48 // st3/v8h-post
	st3 {v3.2s, v4.2s, v5.2s}, [x20] // st3/v2s
	st3 {v3.2s, v4.2s, v5.2s}, [sp], #24 // st3/v2s-post
	st3 {v3.4s, v4.4s, v5.4s}, [x20] // st3/v4s
	st3 {v3.4s, v4.4s, v5.4s}, [sp], #48 // st3/v4s-post
	st3 {v3.2d, v4.2d, v5.2d}, [x20] // st3/v2d
	st3 {v3.2d, v4.2d, v5.2d}, [sp], #48 // st3/v2d-post
	st3 {v3.b, v4.b, v5.b}[0], [x20] // st3/lane_b
	st3 {v3.b, v4.b, v5.b}[0], [sp], #3 // st3/lane_b-post
	st3 {v3.h, v4.h, v5.h}[0], [x20] // st3/lane_h
	st3 {v3.h, v4.h, v5.h}[0], [sp], #6 // st3/lane_h-post
	st3 {v3.s, v4.s, v5.s}[0], [x20] // st3/lane_s
	st3 {v3.s, v4.s, v5.s}[0], [sp], #12 // st3/lane_s-post
	st3 {v3.d, v4.d, v5.d}[0], [x20] // st3/lane_d
	st3 {v3.d, v4.d, v5.d}[0], [sp], #24 // st3/lane_d-post
	ld3 {v3.8b, v4.8b, v5.8b}, [x20] // ld3/v8b
	ld3 {v3.8b, v4.8b, v5.8b}, [sp], #24 // ld3/v8b-post
	ld3 {v3.16b, v4.16b, v5.16b}, [x20] // ld3/v16b
	ld3 {v3.16b, v4.16b, v5.16b}, [sp], #48 // ld3/v16b-post
	ld3 {v3.4h, v4.4h, v5.4h}, [x20] // ld3/v4h
	ld3 {v3.4h, v4.4h, v5.4h}, [sp], #24 // ld3/v4h-post
	ld3 {v3.8h, v4.8h, v5.8h}, [x20] // ld3/v8h
	ld3 {v3.8h, v4.8h, v5.8h}, [sp], #48 // ld3/v8h-post
	ld3 {v3.2s, v4.2s, v5.2s}, [x20] // ld3/v2s
	ld3 {v3.2s, v4.2s, v5.2s}, [sp], #24 // ld3/v2s-post
	ld3 {v3.4s, v4.4s, v5.4s}, [x20] // ld3/v4s
	ld3 {v3.4s, v4.4s, v5.4s}, [sp], #48 // ld3/v4s-post
	ld3 {v3.2d, v4.2d, v5.2d}, [x20] // ld3/v2d
	ld3 {v3.2d, v4.2d, v5.2d}, [sp], #48 // ld3/v2d-post
	ld3 {v3.b, v4.b, v5.b}[0], [x20] // ld3/lane_b
	ld3 {v3.b, v4.b, v5.b}[0], [sp], #3 // ld3/lane_b-post
	ld3 {v3.h, v4.h, v5.h}[0], [x20] // ld3/lane_h
	ld3 {v3.h, v4.h, v5.h}[0], [sp], #6 // ld3/lane_h-post
	ld3 {v3.s, v4.s, v5.s}[0], [x20] // ld3/lane_s
	ld3 {v3.s, v4.s, v5.s}[0], [sp], #12 // ld3/lane_s-post
	ld3 {v3.d, v4.d, v5.d}[0], [x20] // ld3/lane_d
	ld3 {v3.d, v4.d, v5.d}[0], [sp], #24 // ld3/lane_d-post
	ld3r {v3.8b, v4.8b, v5.8b}, [x20] // ld3r/v8b
	ld3r {v3.8b, v4.8b, v5.8b}, [sp], #3 // ld3r/v8b-post
	ld3r {v3.16b, v4.16b, v5.16b}, [x20] // ld3r/v16b
	ld3r {v3.16b, v4.16b, v5.16b}, [sp], #3 // ld3r/v16b-post
	ld3r {v3.4h, v4.4h, v5.4h}, [x20] // ld3r/v4h
	ld3r {v3.4h, v4.4h, v5.4h}, [sp], #6 // ld3r/v4h-post
	ld3r {v3.8h, v4.8h, v5.8h}, [x20] // ld3r/v8h
	ld3r {v3.8h, v4.8h, v5.8h}, [sp], #6 // ld3r/v8h-post
	ld3r {v3.2s, v4.2s, v5.2s}, [x20] // ld3r/v2s
	ld3r {v3.2s, v4.2s, v5.2s}, [sp], #12 // ld3r/v2s-post
	ld3r {v3.4s, v4.4s, v5.4s}, [x20] // ld3r/v4s
	ld3r {v3.4s, v4.4s, v5.4s}, [sp], #12 // ld3r/v4s-post
	ld3r {v3.1d, v4.1d, v5.1d}, [x20] // ld3r/v1d
	ld3r {v3.1d, v4.1d, v5.1d}, [sp], #24 // ld3r/v1d-post
	ld3r {v3.2d, v4.2d, v5.2d}, [x20] // ld3r/v2d
	ld3r {v3.2d, v4.2d, v5.2d}, [sp], #24 // ld3r/v2d-post
	st4 {v3.8b, v4.8b, v5.8b, v6.8b}, [x20] // st4/v8b
	st4 {v3.8b, v4.8b, v5.8b, v6.8b}, [sp], #32 // st4/v8b-post
	st4 {v3.16b, v4.16b, v5.16b, v6.16b}, [x20] // st4/v16b
	st4 {v3.16b, v4.16b, v5.16b, v6.16b}, [sp], #64 // st4/v16b-post
	st4 {v3.4h, v4.4h, v5.4h, v6.4h}, [x20] // st4/v4h
	st4 {v3.4h, v4.4h, v5.4h, v6.4h}, [sp], #32 // st4/v4h-post
	st4 {v3.8h, v4.8h, v5.8h, v6.8h}, [x20] // st4/v8h
	st4 {v3.8h, v4.8h, v5.8h, v6.8h}, [sp], #64 // st4/v8h-post
	st4 {v3.2s, v4.2s, v5.2s, v6.2s}, [x20] // st4/v2s
	st4 {v3.2s, v4.2s, v5.2s, v6.2s}, [sp], #32 // st4/v2s-post
	st4 {v3.4s, v4.4s, v5.4s, v6.4s}, [x20] // st4/v4s
	st4 {v3.4s, v4.4s, v5.4s, v6.4s}, [sp], #64 // st4/v4s-post
	st4 {v3.2d, v4.2d, v5.2d, v6.2d}, [x20] // st4/v2d
	st4 {v3.2d, v4.2d, v5.2d, v6.2d}, [sp], #64 // st4/v2d-post
	st4 {v3.b, v4.b, v5.b, v6.b}[0], [x20] // st4/lane_b
	st4 {v3.b, v4.b, v5.b, v6.b}[0], [sp], #4 // st4/lane_b-post
	st4 {v3.h, v4.h, v5.h, v6.h}[0], [x20] // st4/lane_h
	st4 {v3.h, v4.h, v5.h, v6.h}[0], [sp], #8 // st4/lane_h-post
	st4 {v3.s, v4.s, v5.s, v6.s}[0], [x20] // st4/lane_s
	st4 {v3.s, v4.s, v5.s, v6.s}[0], [sp], #16 // st4/lane_s-post
	st4 {v3.d, v4.d, v5.d, v6.d}[0], [x20] // st4/lane_d
	st4 {v3.d, v4.d, v5.d, v6.d}[0], [sp], #32 // st4/lane_d-post
	ld4 {v3.8b, v4.8b, v5.8b, v6.8b}, [x20] // ld4/v8b
	ld4 {v3.8b, v4.8b, v5.8b, v6.8b}, [sp], #32 // ld4/v8b-post
	ld4 {v3.16b, v4.16b, v5.16b, v6.16b}, [x20] // ld4/v16b
	ld4 {v3.16b, v4.16b, v5.16b, v6.16b}, [sp], #64 // ld4/v16b-post
	ld4 {v3.4h, v4.4h, v5.4h, v6.4h}, [x20] // ld4/v4h
	ld4 {v3.4h, v4.4h, v5.4h, v6.4h}, [sp], #32 // ld4/v4h-post
	ld4 {v3.8h, v4.8h, v5.8h, v6.8h}, [x20] // ld4/v8h
	ld4 {v3.8h, v4.8h, v5.8h, v6.8h}, [sp], #64 // ld4/v8h-post
	ld4 {v3.2s, v4.2s, v5.2s, v6.2s}, [x20] // ld4/v2s
	ld4 {v3.2s, v4.2s, v5.2s, v6.2s}, [sp], #32 // ld4/v2s-post
	ld4 {v3.4s, v4.4s, v5.4s, v6.4s}, [x20] // ld4/v4s
	ld4 {v3.4s, v4.4s, v5.4s, v6.4s}, [sp], #64 // ld4/v4s-post
	ld4 {v3.2d, v4.2d, v5.2d, v6.2d}, [x20] // ld4/v2d
	ld4 {v3.2d, v4.2d, v5.2d, v6.2d}, [sp], #64 // ld4/v2d-post
	ld4 {v3.b, v4.b, v5.b, v6.b}[0], [x20] // ld4/lane_b
	ld4 {v3.b, v4.b, v5.b, v6.b}[0], [sp], #4 // ld4/lane_b-post
	ld4 {v3.h, v4.h, v5.h, v6.h}[0], [x20] // ld4/lane_h
	ld4 {v3.h, v4.h, v5.h, v6.h}[0], [sp], #8 // ld4/lane_h-post
	ld4 {v3.s, v4.s, v5.s, v6.s}[0], [x20] // ld4/lane_s
	ld4 {v3.s, v4.s, v5.s, v6.s}[0], [sp], #16 // ld4/lane_s-post
	ld4 {v3.d, v4.d, v5.d, v6.d}[0], [x20] // ld4/lane_d
	ld4 {v3.d, v4.d, v5.d, v6.d}[0], [sp], #32 // ld4/lane_d-post
	ld4r {v3.8b, v4.8b, v5.8b, v6.8b}, [x20] // ld4r/v8b
	ld4r {v3.8b, v4.8b, v5.8b, v6.8b}, [sp], #4 // ld4r/v8b-post
	ld4r {v3.16b, v4.16b, v5.16b, v6.16b}, [x20] // ld4r/v16b
	ld4r {v3.16b, v4.16b, v5.16b, v6.16b}, [sp], #4 // ld4r/v16b-post
	ld4r {v3.4h, v4.4h, v5.4h, v6.4h}, [x20] // ld4r/v4h
	ld4r {v3.4h, v4.4h, v5.4h, v6.4h}, [sp], #8 // ld4r/v4h-post
	ld4r {v3.8h, v4.8h, v5.8h, v6.8h}, [x20] // ld4r/v8h
	ld4r {v3.8h, v4.8h, v5.8h, v6.8h}, [sp], #8 // ld4r/v8h-post
	ld4r {v3.2s, v4.2s, v5.2s, v6.2s}, [x20] // ld4r/v2s
	ld4r {v3.2s, v4.2s, v5.2s, v6.2s}, [sp], #16 // ld4r/v2s-post
	ld4r {v3.4s, v4.4s, v5.4s, v6.4s}, [x20] // ld4r/v4s
	ld4r {v3.4s, v4.4s, v5.4s, v6.4s}, [sp], #16 // ld4r/v4s-post
	ld4r {v3.1d, v4.1d, v5.1d, v6.1d}, [x20] // ld4r/v1d
	ld4r {v3.1d, v4.1d, v5.1d, v6.1d}, [sp], #32 // ld4r/v1d-post
	ld4r {v3.2d, v4.2d, v5.2d, v6.2d}, [x20] // ld4r/v2d
	ld4r {v3.2d, v4.2d, v5.2d, v6.2d}, [sp], #32 // ld4r/v2d-post
	uzp1 v1.8b, v18.8b, v31.8b // uzp1/v8b
	uzp1 v1.16b, v18.16b, v31.16b // uzp1/v16b
	uzp1 v1.4h, v18.4h, v31.4h // uzp1/v4h
	uzp1 v1.8h, v18.8h, v31.8h // uzp1/v8h
	uzp1 v1.2s, v18.2s, v31.2s // uzp1/v2s
	uzp1 v1.4s, v18.4s, v31.4s // uzp1/v4s
	uzp1 v1.2d, v18.2d, v31.2d // uzp1/v2d
	trn1 v1.8b, v18.8b, v31.8b // trn1/v8b
	trn1 v1.16b, v18.16b, v31.16b // trn1/v16b
	trn1 v1.4h, v18.4h, v31.4h // trn1/v4h
	trn1 v1.8h, v18.8h, v31.8h // trn1/v8h
	trn1 v1.2s, v18.2s, v31.2s // trn1/v2s
	trn1 v1.4s, v18.4s, v31.4s // trn1/v4s
	trn1 v1.2d, v18.2d, v31.2d // trn1/v2d
	zip1 v1.8b, v18.8b, v31.8b // zip1/v8b
	zip1 v1.16b, v18.16b, v31.16b // zip1/v16b
	zip1 v1.4h, v18.4h, v31.4h // zip1/v4h
	zip1 v1.8h, v18.8h, v31.8h // zip1/v8h
	zip1 v1.2s, v18.2s, v31.2s // zip1/v2s
	zip1 v1.4s, v18.4s, v31.4s // zip1/v4s
	zip1 v1.2d, v18.2d, v31.2d // zip1/v2d
	uzp2 v1.8b, v18.8b, v31.8b // uzp2/v8b
	uzp2 v1.16b, v18.16b, v31.16b // uzp2/v16b
	uzp2 v1.4h, v18.4h, v31.4h // uzp2/v4h
	uzp2 v1.8h, v18.8h, v31.8h // uzp2/v8h
	uzp2 v1.2s, v18.2s, v31.2s // uzp2/v2s
	uzp2 v1.4s, v18.4s, v31.4s // uzp2/v4s
	uzp2 v1.2d, v18.2d, v31.2d // uzp2/v2d
	trn2 v1.8b, v18.8b, v31.8b // trn2/v8b
	trn2 v1.16b, v18.16b, v31.16b // trn2/v16b
	trn2 v1.4h, v18.4h, v31.4h // trn2/v4h
	trn2 v1.8h, v18.8h, v31.8h // trn2/v8h
	trn2 v1.2s, v18.2s, v31.2s // trn2/v2s
	trn2 v1.4s, v18.4s, v31.4s // trn2/v4s
	trn2 v1.2d, v18.2d, v31.2d // trn2/v2d
	zip2 v1.8b, v18.8b, v31.8b // zip2/v8b
	zip2 v1.16b, v18.16b, v31.16b // zip2/v16b
	zip2 v1.4h, v18.4h, v31.4h // zip2/v4h
	zip2 v1.8h, v18.8h, v31.8h // zip2/v8h
	zip2 v1.2s, v18.2s, v31.2s // zip2/v2s
	zip2 v1.4s, v18.4s, v31.4s // zip2/v4s
	zip2 v1.2d, v18.2d, v31.2d // zip2/v2d
	ext v1.8b, v18.8b, v31.8b, #0 // ext/v8b
	tbl v1.8b, {v3.16b}, v31.8b // tbl/v8b-1
	tbx v1.8b, {v3.16b}, v31.8b // tbx/v8b-1
	tbl v1.8b, {v3.16b, v4.16b}, v31.8b // tbl/v8b-2
	tbx v1.8b, {v3.16b, v4.16b}, v31.8b // tbx/v8b-2
	tbl v1.8b, {v3.16b, v4.16b, v5.16b}, v31.8b // tbl/v8b-3
	tbx v1.8b, {v3.16b, v4.16b, v5.16b}, v31.8b // tbx/v8b-3
	tbl v1.8b, {v3.16b, v4.16b, v5.16b, v6.16b}, v31.8b // tbl/v8b-4
	tbx v1.8b, {v3.16b, v4.16b, v5.16b, v6.16b}, v31.8b // tbx/v8b-4
	ext v1.16b, v18.16b, v31.16b, #0 // ext/v16b
	tbl v1.16b, {v3.16b}, v31.16b // tbl/v16b-1
	tbx v1.16b, {v3.16b}, v31.16b // tbx/v16b-1
	tbl v1.16b, {v3.16b, v4.16b}, v31.16b // tbl/v16b-2
	tbx v1.16b, {v3.16b, v4.16b}, v31.16b // tbx/v16b-2
	tbl v1.16b, {v3.16b, v4.16b, v5.16b}, v31.16b // tbl/v16b-3
	tbx v1.16b, {v3.16b, v4.16b, v5.16b}, v31.16b // tbx/v16b-3
	tbl v1.16b, {v3.16b, v4.16b, v5.16b, v6.16b}, v31.16b // tbl/v16b-4
	tbx v1.16b, {v3.16b, v4.16b, v5.16b, v6.16b}, v31.16b // tbx/v16b-4
	mul v27.4h, v18.4h, v15.h[0] // mul/v4h-element
	mul v27.8h, v18.8h, v15.h[0] // mul/v8h-element
	mul v27.2s, v18.2s, v31.s[0] // mul/v2s-element
	mul v27.4s, v18.4s, v31.s[0] // mul/v4s-element
	mla v27.4h, v18.4h, v15.h[0] // mla/v4h-element
	mla v27.8h, v18.8h, v15.h[0] // mla/v8h-element
	mla v27.2s, v18.2s, v31.s[0] // mla/v2s-element
	mla v27.4s, v18.4s, v31.s[0] // mla/v4s-element
	mls v27.4h, v18.4h, v15.h[0] // mls/v4h-element
	mls v27.8h, v18.8h, v15.h[0] // mls/v8h-element
	mls v27.2s, v18.2s, v31.s[0] // mls/v2s-element
	mls v27.4s, v18.4s, v31.s[0] // mls/v4s-element
	sqdmulh v27.4h, v18.4h, v15.h[0] // sqdmulh/v4h-element
	sqdmulh v27.8h, v18.8h, v15.h[0] // sqdmulh/v8h-element
	sqdmulh v27.2s, v18.2s, v31.s[0] // sqdmulh/v2s-element
	sqdmulh v27.4s, v18.4s, v31.s[0] // sqdmulh/v4s-element
	sqdmulh h27, h18, v15.h[0] // sqdmulh/h-element
	sqdmulh s27, s18, v31.s[0] // sqdmulh/s-element
	sqrdmulh v27.4h, v18.4h, v15.h[0] // sqrdmulh/v4h-element
	sqrdmulh v27.8h, v18.8h, v15.h[0] // sqrdmulh/v8h-element
	sqrdmulh v27.2s, v18.2s, v31.s[0] // sqrdmulh/v2s-element
	sqrdmulh v27.4s, v18.4s, v31.s[0] // sqrdmulh/v4s-element
	sqrdmulh h27, h18, v15.h[0] // sqrdmulh/h-element
	sqrdmulh s27, s18, v31.s[0] // sqrdmulh/s-element
	sqrdmlah v27.4h, v18.4h, v15.h[0] // sqrdmlah/v4h-element
	sqrdmlah v27.8h, v18.8h, v15.h[0] // sqrdmlah/v8h-element
	sqrdmlah v27.2s, v18.2s, v31.s[0] // sqrdmlah/v2s-element
	sqrdmlah v27.4s, v18.4s, v31.s[0] // sqrdmlah/v4s-element
	sqrdmlah h27, h18, v15.h[0] // sqrdmlah/h-element
	sqrdmlah s27, s18, v31.s[0] // sqrdmlah/s-element
	sqrdmlsh v27.4h, v18.4h, v15.h[0] // sqrdmlsh/v4h-element
	sqrdmlsh v27.8h, v18.8h, v15.h[0] // sqrdmlsh/v8h-element
	sqrdmlsh v27.2s, v18.2s, v31.s[0] // sqrdmlsh/v2s-element
	sqrdmlsh v27.4s, v18.4s, v31.s[0] // sqrdmlsh/v4s-element
	sqrdmlsh h27, h18, v15.h[0] // sqrdmlsh/h-element
	sqrdmlsh s27, s18, v31.s[0] // sqrdmlsh/s-element
	smlal v27.4s, v18.4h, v15.h[0] // smlal/v4s-element
	smlal2 v27.4s, v18.8h, v15.h[0] // smlal2/v4s-element
	smlal v27.2d, v18.2s, v31.s[0] // smlal/v2d-element
	smlal2 v27.2d, v18.4s, v31.s[0] // smlal2/v2d-element
	sqdmlal v27.4s, v18.4h, v15.h[0] // sqdmlal/v4s-element
	sqdmlal2 v27.4s, v18.8h, v15.h[0] // sqdmlal2/v4s-element
	sqdmlal s27, h18, v15.h[0] // sqdmlal/s-element
	sqdmlal v27.2d, v18.2s, v31.s[0] // sqdmlal/v2d-element
	sqdmlal2 v27.2d, v18.4s, v31.s[0] // sqdmlal2/v2d-element
	sqdmlal d27, s18, v31.s[0] // sqdmlal/d-element
	smlsl v27.4s, v18.4h, v15.h[0] // smlsl/v4s-element
	smlsl2 v27.4s, v18.8h, v15.h[0] // smlsl2/v4s-element
	smlsl v27.2d, v18.2s, v31.s[0] // smlsl/v2d-element
	smlsl2 v27.2d, v18.4s, v31.s[0] // smlsl2/v2d-element
	sqdmlsl v27.4s, v18.4h, v15.h[0] // sqdmlsl/v4s-element
	sqdmlsl2 v27.4s, v18.8h, v15.h[0] // sqdmlsl2/v4s-element
	sqdmlsl s27, h18, v15.h[0] // sqdmlsl/s-element
	sqdmlsl v27.2d, v18.2s, v31.s[0] // sqdmlsl/v2d-element
	sqdmlsl2 v27.2d, v18.4s, v31.s[0] // sqdmlsl2/v2d-element
	sqdmlsl d27, s18, v31.s[0] // sqdmlsl/d-element
	smull v27.8h, v18.8b, v31.8b // smull/v8h-v8b
	smull v27.4s, v18.4h, v31.4h // smull/v4s-v4h
	smull v27.2d, v18.2s, v31.2s // smull/v2d-v2s
	smull2 v27.4s, v18.8h, v31.8h // smull2/v4s-v8h
	umull v27.8h, v18.8b, v31.8b // umull/v8h-v8b
	umull v27.4s, v18.4h, v31.4h // umull/v4s-v4h
	umull v27.2d, v18.2s, v31.2s // umull/v2d-v2s
	smlal v27.8h, v18.8b, v31.8b // smlal/v8h-v8b
	smlal v27.4s, v18.4h, v31.4h // smlal/v4s-v4h
	smlal v27.2d, v18.2s, v31.2s // smlal/v2d-v2s
	umlal v27.8h, v18.8b, v31.8b // umlal/v8h-v8b
	umlal v27.4s, v18.4h, v31.4h // umlal/v4s-v4h
	umlal v27.2d, v18.2s, v31.2s // umlal/v2d-v2s
	smlsl v27.8h, v18.8b, v31.8b // smlsl/v8h-v8b
	smlsl v27.4s, v18.4h, v31.4h // smlsl/v4s-v4h
	smlsl v27.2d, v18.2s, v31.2s // smlsl/v2d-v2s
	umlsl v27.8h, v18.8b, v31.8b // umlsl/v8h-v8b
	umlsl v27.4s, v18.4h, v31.4h // umlsl/v4s-v4h
	umlsl v27.2d, v18.2s, v31.2s // umlsl/v2d-v2s
	smull v27.4s, v18.4h, v15.h[0] // smull/v4s-element
	smull2 v27.4s, v18.8h, v15.h[0] // smull2/v4s-element
	smull v27.2d, v18.2s, v31.s[0] // smull/v2d-element
	smull2 v27.2d, v18.4s, v31.s[0] // smull2/v2d-element
	sqdmull v27.4s, v18.4h, v15.h[0] // sqdmull/v4s-element
	sqdmull2 v27.4s, v18.8h, v15.h[0] // sqdmull2/v4s-element
	sqdmull s27, h18, v15.h[0] // sqdmull/s-element
	sqdmull v27.2d, v18.2s, v31.s[0] // sqdmull/v2d-element
	sqdmull2 v27.2d, v18.4s, v31.s[0] // sqdmull2/v2d-element
	sqdmull d27, s18, v31.s[0] // sqdmull/d-element
	umlal v27.4s, v18.4h, v15.h[0] // umlal/v4s-element
	umlal2 v27.4s, v18.8h, v15.h[0] // umlal2/v4s-element
	umlal v27.2d, v18.2s, v31.s[0] // umlal/v2d-element
	umlal2 v27.2d, v18.4s, v31.s[0] // umlal2/v2d-element
	umlsl v27.4s, v18.4h, v15.h[0] // umlsl/v4s-element
	umlsl2 v27.4s, v18.8h, v15.h[0] // umlsl2/v4s-element
	umlsl v27.2d, v18.2s, v31.s[0] // umlsl/v2d-element
	umlsl2 v27.2d, v18.4s, v31.s[0] // umlsl2/v2d-element
	umull v27.4s, v18.4h, v15.h[0] // umull/v4s-element
	umull2 v27.4s, v18.8h, v15.h[0] // umull2/v4s-element
	umull v27.2d, v18.2s, v31.s[0] // umull/v2d-element
	umull2 v27.2d, v18.4s, v31.s[0] // umull2/v2d-element
	fmla v27.4h, v18.4h, v15.h[0] // fmla/v4h-element
	fmla v27.8h, v18.8h, v15.h[0] // fmla/v8h-element
	fmla h27, h18, v15.h[0] // fmla/h-element
	fmla s27, s18, v31.s[0] // fmla/s-element
	fmla d27, d18, v31.d[0] // fmla/d-element
	fmls v27.4h, v18.4h, v15.h[0] // fmls/v4h-element
	fmls v27.8h, v18.8h, v15.h[0] // fmls/v8h-element
	fmls h27, h18, v15.h[0] // fmls/h-element
	fmls s27, s18, v31.s[0] // fmls/s-element
	fmls d27, d18, v31.d[0] // fmls/d-element
	fmul v27.4h, v18.4h, v15.h[0] // fmul/v4h-element
	fmul v27.8h, v18.8h, v15.h[0] // fmul/v8h-element
	fmul h27, h18, v15.h[0] // fmul/h-element
	fmul s27, s18, v31.s[0] // fmul/s-element
	fmul d27, d18, v31.d[0] // fmul/d-element
	fmulx v27.4h, v18.4h, v15.h[0] // fmulx/v4h-element
	fmulx v27.8h, v18.8h, v15.h[0] // fmulx/v8h-element
	fmulx v27.2s, v18.2s, v31.s[0] // fmulx/v2s-element
	fmulx v27.4s, v18.4s, v31.s[0] // fmulx/v4s-element
	fmulx v27.2d, v18.2d, v31.d[0] // fmulx/v2d-element
	fmulx h27, h18, v15.h[0] // fmulx/h-element
	fmulx s27, s18, v31.s[0] // fmulx/s-element
	fmulx d27, d18, v31.d[0] // fmulx/d-element
	sdot v27.2s, v18.8b, v31.4b[0] // sdot/v2s-element
	sdot v27.4s, v18.16b, v31.4b[0] // sdot/v4s-element
	udot v27.2s, v18.8b, v31.4b[0] // udot/v2s-element
	udot v27.4s, v18.16b, v31.4b[0] // udot/v4s-element
	usdot v27.2s, v18.8b, v31.4b[0] // usdot/v2s-element
	usdot v27.4s, v18.16b, v31.4b[0] // usdot/v4s-element
	sudot v27.2s, v18.8b, v31.4b[0] // sudot/v2s-element
	sudot v27.4s, v18.16b, v31.4b[0] // sudot/v4s-element
	bfdot v27.2s, v18.4h, v31.2h[0] // bfdot/v2s-element
	bfdot v27.4s, v18.8h, v31.2h[0] // bfdot/v4s-element
	fmlal v27.2s, v18.2h, v15.h[0] // fmlal/v2s-element
	fmlal v27.4s, v18.4h, v15.h[0] // fmlal/v4s-element
	fmlsl v27.2s, v18.2h, v15.h[0] // fmlsl/v2s-element
	fmlsl v27.4s, v18.4h, v15.h[0] // fmlsl/v4s-element
	fmlal2 v27.2s, v18.2h, v15.h[0] // fmlal2/v2s-element
	fmlal2 v27.4s, v18.4h, v15.h[0] // fmlal2/v4s-element
	fmlsl2 v27.2s, v18.2h, v15.h[0] // fmlsl2/v2s-element
	fmlsl2 v27.4s, v18.4h, v15.h[0] // fmlsl2/v4s-element
	bfmlalb v27.4s, v18.8h, v15.h[0] // bfmlalb/v4s-element
	bfmlalt v27.4s, v18.8h, v15.h[0] // bfmlalt/v4s-element
	fcmla v27.4h, v18.4h, v15.h[0], #0 // fcmla/v4h-element
	fcmla v27.8h, v18.8h, v15.h[0], #0 // fcmla/v8h-element
	fcmla v27.4s, v18.4s, v31.s[0], #0 // fcmla/v4s-element
	sqadd v1.8b, v18.8b, v31.8b // sqadd/v8b
	sqadd v1.16b, v18.16b, v31.16b // sqadd/v16b
	sqadd v1.4h, v18.4h, v31.4h // sqadd/v4h
	sqadd v1.8h, v18.8h, v31.8h // sqadd/v8h
	sqadd v1.2s, v18.2s, v31.2s // sqadd/v2s
	sqadd v1.4s, v18.4s, v31.4s // sqadd/v4s
	sqadd v1.2d, v18.2d, v31.2d // sqadd/v2d
	sqadd b1, b18, b31 // sqadd/b
	sqadd h1, h18, h31 // sqadd/h
	sqadd s1, s18, s31 // sqadd/s
	sqadd d1, d18, d31 // sqadd/d
	uqadd v1.8b, v18.8b, v31.8b // uqadd/v8b
	uqadd v1.16b, v18.16b, v31.16b // uqadd/v16b
	uqadd v1.4h, v18.4h, v31.4h // uqadd/v4h
	uqadd v1.8h, v18.8h, v31.8h // uqadd/v8h
	uqadd v1.2s, v18.2s, v31.2s // uqadd/v2s
	uqadd v1.4s, v18.4s, v31.4s // uqadd/v4s
	uqadd v1.2d, v18.2d, v31.2d // uqadd/v2d
	uqadd b1, b18, b31 // uqadd/b
	uqadd h1, h18, h31 // uqadd/h
	uqadd s1, s18, s31 // uqadd/s
	uqadd d1, d18, d31 // uqadd/d
	sqsub v1.8b, v18.8b, v31.8b // sqsub/v8b
	sqsub v1.16b, v18.16b, v31.16b // sqsub/v16b
	sqsub v1.4h, v18.4h, v31.4h // sqsub/v4h
	sqsub v1.8h, v18.8h, v31.8h // sqsub/v8h
	sqsub v1.2s, v18.2s, v31.2s // sqsub/v2s
	sqsub v1.4s, v18.4s, v31.4s // sqsub/v4s
	sqsub v1.2d, v18.2d, v31.2d // sqsub/v2d
	sqsub b1, b18, b31 // sqsub/b
	sqsub h1, h18, h31 // sqsub/h
	sqsub s1, s18, s31 // sqsub/s
	sqsub d1, d18, d31 // sqsub/d
	uqsub v1.8b, v18.8b, v31.8b // uqsub/v8b
	uqsub v1.16b, v18.16b, v31.16b // uqsub/v16b
	uqsub v1.4h, v18.4h, v31.4h // uqsub/v4h
	uqsub v1.8h, v18.8h, v31.8h // uqsub/v8h
	uqsub v1.2s, v18.2s, v31.2s // uqsub/v2s
	uqsub v1.4s, v18.4s, v31.4s // uqsub/v4s
	uqsub v1.2d, v18.2d, v31.2d // uqsub/v2d
	uqsub b1, b18, b31 // uqsub/b
	uqsub h1, h18, h31 // uqsub/h
	uqsub s1, s18, s31 // uqsub/s
	uqsub d1, d18, d31 // uqsub/d
	sqshl v1.8b, v18.8b, v31.8b // sqshl/v8b
	sqshl v1.16b, v18.16b, v31.16b // sqshl/v16b
	sqshl v1.4h, v18.4h, v31.4h // sqshl/v4h
	sqshl v1.8h, v18.8h, v31.8h // sqshl/v8h
	sqshl v1.2s, v18.2s, v31.2s // sqshl/v2s
	sqshl v1.4s, v18.4s, v31.4s // sqshl/v4s
	sqshl v1.2d, v18.2d, v31.2d // sqshl/v2d
	sqshl b1, b18, b31 // sqshl/b
	sqshl h1, h18, h31 // sqshl/h
	sqshl s1, s18, s31 // sqshl/s
	sqshl d1, d18, d31 // sqshl/d
	uqshl v1.8b, v18.8b, v31.8b // uqshl/v8b
	uqshl v1.16b, v18.16b, v31.16b // uqshl/v16b
	uqshl v1.4h, v18.4h, v31.4h // uqshl/v4h
	uqshl v1.8h, v18.8h, v31.8h // uqshl/v8h
	uqshl v1.2s, v18.2s, v31.2s // uqshl/v2s
	uqshl v1.4s, v18.4s, v31.4s // uqshl/v4s
	uqshl v1.2d, v18.2d, v31.2d // uqshl/v2d
	uqshl b1, b18, b31 // uqshl/b
	uqshl h1, h18, h31 // uqshl/h
	uqshl s1, s18, s31 // uqshl/s
	uqshl d1, d18, d31 // uqshl/d
	sqrshl v1.8b, v18.8b, v31.8b // sqrshl/v8b
	sqrshl v1.16b, v18.16b, v31.16b // sqrshl/v16b
	sqrshl v1.4h, v18.4h, v31.4h // sqrshl/v4h
	sqrshl v1.8h, v18.8h, v31.8h // sqrshl/v8h
	sqrshl v1.2s, v18.2s, v31.2s // sqrshl/v2s
	sqrshl v1.4s, v18.4s, v31.4s // sqrshl/v4s
	sqrshl v1.2d, v18.2d, v31.2d // sqrshl/v2d
	sqrshl b1, b18, b31 // sqrshl/b
	sqrshl h1, h18, h31 // sqrshl/h
	sqrshl s1, s18, s31 // sqrshl/s
	sqrshl d1, d18, d31 // sqrshl/d
	uqrshl v1.8b, v18.8b, v31.8b // uqrshl/v8b
	uqrshl v1.16b, v18.16b, v31.16b // uqrshl/v16b
	uqrshl v1.4h, v18.4h, v31.4h // uqrshl/v4h
	uqrshl v1.8h, v18.8h, v31.8h // uqrshl/v8h
	uqrshl v1.2s, v18.2s, v31.2s // uqrshl/v2s
	uqrshl v1.4s, v18.4s, v31.4s // uqrshl/v4s
	uqrshl v1.2d, v18.2d, v31.2d // uqrshl/v2d
	uqrshl b1, b18, b31 // uqrshl/b
	uqrshl h1, h18, h31 // uqrshl/h
	uqrshl s1, s18, s31 // uqrshl/s
	uqrshl d1, d18, d31 // uqrshl/d
	sqabs v1.8b, v18.8b // sqabs/v8b
	sqabs v1.16b, v18.16b // sqabs/v16b
	sqabs v1.4h, v18.4h // sqabs/v4h
	sqabs v1.8h, v18.8h // sqabs/v8h
	sqabs v1.2s, v18.2s // sqabs/v2s
	sqabs v1.4s, v18.4s // sqabs/v4s
	sqabs v1.2d, v18.2d // sqabs/v2d
	sqabs b1, b18 // sqabs/b
	sqabs h1, h18 // sqabs/h
	sqabs s1, s18 // sqabs/s
	sqabs d1, d18 // sqabs/d
	sqneg v1.8b, v18.8b // sqneg/v8b
	sqneg v1.16b, v18.16b // sqneg/v16b
	sqneg v1.4h, v18.4h // sqneg/v4h
	sqneg v1.8h, v18.8h // sqneg/v8h
	sqneg v1.2s, v18.2s // sqneg/v2s
	sqneg v1.4s, v18.4s // sqneg/v4s
	sqneg v1.2d, v18.2d // sqneg/v2d
	sqneg b1, b18 // sqneg/b
	sqneg h1, h18 // sqneg/h
	sqneg s1, s18 // sqneg/s
	sqneg d1, d18 // sqneg/d
	suqadd v1.8b, v18.8b // suqadd/v8b
	suqadd v1.16b, v18.16b // suqadd/v16b
	suqadd v1.4h, v18.4h // suqadd/v4h
	suqadd v1.8h, v18.8h // suqadd/v8h
	suqadd v1.2s, v18.2s // suqadd/v2s
	suqadd v1.4s, v18.4s // suqadd/v4s
	suqadd v1.2d, v18.2d // suqadd/v2d
	suqadd b1, b18 // suqadd/b
	suqadd h1, h18 // suqadd/h
	suqadd s1, s18 // suqadd/s
	suqadd d1, d18 // suqadd/d
	usqadd v1.8b, v18.8b // usqadd/v8b
	usqadd v1.16b, v18.16b // usqadd/v16b
	usqadd v1.4h, v18.4h // usqadd/v4h
	usqadd v1.8h, v18.8h // usqadd/v8h
	usqadd v1.2s, v18.2s // usqadd/v2s
	usqadd v1.4s, v18.4s // usqadd/v4s
	usqadd v1.2d, v18.2d // usqadd/v2d
	usqadd b1, b18 // usqadd/b
	usqadd h1, h18 // usqadd/h
	usqadd s1, s18 // usqadd/s
	usqadd d1, d18 // usqadd/d
	sqdmulh v1.4h, v18.4h, v31.4h // sqdmulh/v4h
	sqdmulh v1.8h, v18.8h, v31.8h // sqdmulh/v8h
	sqdmulh v1.2s, v18.2s, v31.2s // sqdmulh/v2s
	sqdmulh v1.4s, v18.4s, v31.4s // sqdmulh/v4s
	sqdmulh h1, h18, h31 // sqdmulh/h
	sqdmulh s1, s18, s31 // sqdmulh/s
	sqrdmulh v1.4h, v18.4h, v31.4h // sqrdmulh/v4h
	sqrdmulh v1.8h, v18.8h, v31.8h // sqrdmulh/v8h
	sqrdmulh v1.2s, v18.2s, v31.2s // sqrdmulh/v2s
	sqrdmulh v1.4s, v18.4s, v31.4s // sqrdmulh/v4s
	sqrdmulh h1, h18, h31 // sqrdmulh/h
	sqrdmulh s1, s18, s31 // sqrdmulh/s
	sqrdmlah v1.4h, v18.4h, v31.4h // sqrdmlah/v4h
	sqrdmlah v1.8h, v18.8h, v31.8h // sqrdmlah/v8h
	sqrdmlah v1.2s, v18.2s, v31.2s // sqrdmlah/v2s
	sqrdmlah v1.4s, v18.4s, v31.4s // sqrdmlah/v4s
	sqrdmlah h1, h18, h31 // sqrdmlah/h
	sqrdmlah s1, s18, s31 // sqrdmlah/s
	sqrdmlsh v1.4h, v18.4h, v31.4h // sqrdmlsh/v4h
	sqrdmlsh v1.8h, v18.8h, v31.8h // sqrdmlsh/v8h
	sqrdmlsh v1.2s, v18.2s, v31.2s // sqrdmlsh/v2s
	sqrdmlsh v1.4s, v18.4s, v31.4s // sqrdmlsh/v4s
	sqrdmlsh h1, h18, h31 // sqrdmlsh/h
	sqrdmlsh s1, s18, s31 // sqrdmlsh/s
	sqdmlal v1.4s, v18.4h, v31.4h // sqdmlal/v4s
	sqdmlal2 v1.4s, v18.8h, v31.8h // sqdmlal2/v4s
	sqdmlal s1, h18, h31 // sqdmlal/s
	sqdmlal v1.2d, v18.2s, v31.2s // sqdmlal/v2d
	sqdmlal2 v1.2d, v18.4s, v31.4s // sqdmlal2/v2d
	sqdmlal d1, s18, s31 // sqdmlal/d
	sqdmlsl v1.4s, v18.4h, v31.4h // sqdmlsl/v4s
	sqdmlsl2 v1.4s, v18.8h, v31.8h // sqdmlsl2/v4s
	sqdmlsl s1, h18, h31 // sqdmlsl/s
	sqdmlsl v1.2d, v18.2s, v31.2s // sqdmlsl/v2d
	sqdmlsl2 v1.2d, v18.4s, v31.4s // sqdmlsl2/v2d
	sqdmlsl d1, s18, s31 // sqdmlsl/d
	sqdmull v1.4s, v18.4h, v31.4h // sqdmull/v4s
	sqdmull2 v1.4s, v18.8h, v31.8h // sqdmull2/v4s
	sqdmull s1, h18, h31 // sqdmull/s
	sqdmull v1.2d, v18.2s, v31.2s // sqdmull/v2d
	sqdmull2 v1.2d, v18.4s, v31.4s // sqdmull2/v2d
	sqdmull d1, s18, s31 // sqdmull/d
	sqshl v1.8b, v31.8b, #0 // sqshl/v8b-immediate
	sqshl v1.16b, v31.16b, #0 // sqshl/v16b-immediate
	sqshl v1.4h, v31.4h, #0 // sqshl/v4h-immediate
	sqshl v1.8h, v31.8h, #0 // sqshl/v8h-immediate
	sqshl v1.2s, v31.2s, #0 // sqshl/v2s-immediate
	sqshl v1.4s, v31.4s, #0 // sqshl/v4s-immediate
	sqshl v1.2d, v31.2d, #0 // sqshl/v2d-immediate
	sqshl b1, b31, #0 // sqshl/b-immediate
	sqshl h1, h31, #0 // sqshl/h-immediate
	sqshl s1, s31, #0 // sqshl/s-immediate
	sqshl d1, d31, #0 // sqshl/d-immediate
	uqshl v1.8b, v31.8b, #0 // uqshl/v8b-immediate
	uqshl v1.16b, v31.16b, #0 // uqshl/v16b-immediate
	uqshl v1.4h, v31.4h, #0 // uqshl/v4h-immediate
	uqshl v1.8h, v31.8h, #0 // uqshl/v8h-immediate
	uqshl v1.2s, v31.2s, #0 // uqshl/v2s-immediate
	uqshl v1.4s, v31.4s, #0 // uqshl/v4s-immediate
	uqshl v1.2d, v31.2d, #0 // uqshl/v2d-immediate
	uqshl b1, b31, #0 // uqshl/b-immediate
	uqshl h1, h31, #0 // uqshl/h-immediate
	uqshl s1, s31, #0 // uqshl/s-immediate
	uqshl d1, d31, #0 // uqshl/d-immediate
	sqshlu v1.8b, v31.8b, #0 // sqshlu/v8b-immediate
	sqshlu v1.16b, v31.16b, #0 // sqshlu/v16b-immediate
	sqshlu v1.4h, v31.4h, #0 // sqshlu/v4h-immediate
	sqshlu v1.8h, v31.8h, #0 // sqshlu/v8h-immediate
	sqshlu v1.2s, v31.2s, #0 // sqshlu/v2s-immediate
	sqshlu v1.4s, v31.4s, #0 // sqshlu/v4s-immediate
	sqshlu v1.2d, v31.2d, #0 // sqshlu/v2d-immediate
	sqshlu b1, b31, #0 // sqshlu/b-immediate
	sqshlu h1, h31, #0 // sqshlu/h-immediate
	sqshlu s1, s31, #0 // sqshlu/s-immediate
	sqshlu d1, d31, #0 // sqshlu/d-immediate
	sqxtn v1.8b, v31.8h // sqxtn/v8b
	sqxtn2 v1.16b, v31.8h // sqxtn2/v16b
	sqxtn b1, h31 // sqxtn/b
	sqxtn v1.4h, v31.4s // sqxtn/v4h
	sqxtn2 v1.8h, v31.4s // sqxtn2/v8h
	sqxtn h1, s31 // sqxtn/h
	sqxtn v1.2s, v31.2d // sqxtn/v2s
	sqxtn2 v1.4s, v31.2d // sqxtn2/v4s
	sqxtn s1, d31 // sqxtn/s
	uqxtn v1.8b, v31.8h // uqxtn/v8b
	uqxtn2 v1.16b, v31.8h // uqxtn2/v16b
	uqxtn b1, h31 // uqxtn/b
	uqxtn v1.4h, v31.4s // uqxtn/v4h
	uqxtn2 v1.8h, v31.4s // uqxtn2/v8h
	uqxtn h1, s31 // uqxtn/h
	uqxtn v1.2s, v31.2d // uqxtn/v2s
	uqxtn2 v1.4s, v31.2d // uqxtn2/v4s
	uqxtn s1, d31 // uqxtn/s
	sqxtun v1.8b, v31.8h // sqxtun/v8b
	sqxtun2 v1.16b, v31.8h // sqxtun2/v16b
	sqxtun b1, h31 // sqxtun/b
	sqxtun v1.4h, v31.4s // sqxtun/v4h
	sqxtun2 v1.8h, v31.4s // sqxtun2/v8h
	sqxtun h1, s31 // sqxtun/h
	sqxtun v1.2s, v31.2d // sqxtun/v2s
	sqxtun2 v1.4s, v31.2d // sqxtun2/v4s
	sqxtun s1, d31 // sqxtun/s
	sqshrn v1.8b, v31.8h, #1 // sqshrn/v8b
	sqshrn2 v1.16b, v31.8h, #1 // sqshrn2/v16b
	sqshrn b1, h31, #1 // sqshrn/b
	sqshrn v1.4h, v31.4s, #1 // sqshrn/v4h
	sqshrn2 v1.8h, v31.4s, #1 // sqshrn2/v8h
	sqshrn h1, s31, #1 // sqshrn/h
	sqshrn v1.2s, v31.2d, #1 // sqshrn/v2s
	sqshrn2 v1.4s, v31.2d, #1 // sqshrn2/v4s
	sqshrn s1, d31, #1 // sqshrn/s
	sqrshrn v1.8b, v31.8h, #1 // sqrshrn/v8b
	sqrshrn2 v1.16b, v31.8h, #1 // sqrshrn2/v16b
	sqrshrn b1, h31, #1 // sqrshrn/b
	sqrshrn v1.4h, v31.4s, #1 // sqrshrn/v4h
	sqrshrn2 v1.8h, v31.4s, #1 // sqrshrn2/v8h
	sqrshrn h1, s31, #1 // sqrshrn/h
	sqrshrn v1.2s, v31.2d, #1 // sqrshrn/v2s
	sqrshrn2 v1.4s, v31.2d, #1 // sqrshrn2/v4s
	sqrshrn s1, d31, #1 // sqrshrn/s
	uqshrn v1.8b, v31.8h, #1 // uqshrn/v8b
	uqshrn2 v1.16b, v31.8h, #1 // uqshrn2/v16b
	uqshrn b1, h31, #1 // uqshrn/b
	uqshrn v1.4h, v31.4s, #1 // uqshrn/v4h
	uqshrn2 v1.8h, v31.4s, #1 // uqshrn2/v8h
	uqshrn h1, s31, #1 // uqshrn/h
	uqshrn v1.2s, v31.2d, #1 // uqshrn/v2s
	uqshrn2 v1.4s, v31.2d, #1 // uqshrn2/v4s
	uqshrn s1, d31, #1 // uqshrn/s
	uqrshrn v1.8b, v31.8h, #1 // uqrshrn/v8b
	uqrshrn2 v1.16b, v31.8h, #1 // uqrshrn2/v16b
	uqrshrn b1, h31, #1 // uqrshrn/b
	uqrshrn v1.4h, v31.4s, #1 // uqrshrn/v4h
	uqrshrn2 v1.8h, v31.4s, #1 // uqrshrn2/v8h
	uqrshrn h1, s31, #1 // uqrshrn/h
	uqrshrn v1.2s, v31.2d, #1 // uqrshrn/v2s
	uqrshrn2 v1.4s, v31.2d, #1 // uqrshrn2/v4s
	uqrshrn s1, d31, #1 // uqrshrn/s
	sqshrun v1.8b, v31.8h, #1 // sqshrun/v8b
	sqshrun2 v1.16b, v31.8h, #1 // sqshrun2/v16b
	sqshrun b1, h31, #1 // sqshrun/b
	sqshrun v1.4h, v31.4s, #1 // sqshrun/v4h
	sqshrun2 v1.8h, v31.4s, #1 // sqshrun2/v8h
	sqshrun h1, s31, #1 // sqshrun/h
	sqshrun v1.2s, v31.2d, #1 // sqshrun/v2s
	sqshrun2 v1.4s, v31.2d, #1 // sqshrun2/v4s
	sqshrun s1, d31, #1 // sqshrun/s
	sqrshrun v1.8b, v31.8h, #1 // sqrshrun/v8b
	sqrshrun2 v1.16b, v31.8h, #1 // sqrshrun2/v16b
	sqrshrun b1, h31, #1 // sqrshrun/b
	sqrshrun v1.4h, v31.4s, #1 // sqrshrun/v4h
	sqrshrun2 v1.8h, v31.4s, #1 // sqrshrun2/v8h
	sqrshrun h1, s31, #1 // sqrshrun/h
	sqrshrun v1.2s, v31.2d, #1 // sqrshrun/v2s
	sqrshrun2 v1.4s, v31.2d, #1 // sqrshrun2/v4s
	sqrshrun s1, d31, #1 // sqrshrun/s

	// System instructions, named hints, authentication and CASP.
	sys #0, c0, c0, #0 // sys/implicit
	sys #0, c0, c0, #0, xzr // sys/register
	sysl x13, #0, c0, c0, #0 // sysl
	dc zva, x11 // dc/zva
	dc gva, x11 // dc/gva
	dc gzva, x11 // dc/gzva
	dc ivac, x11 // dc/ivac
	dc igvac, x11 // dc/igvac
	dc igsw, x11 // dc/igsw
	dc isw, x11 // dc/isw
	dc igdvac, x11 // dc/igdvac
	dc igdsw, x11 // dc/igdsw
	dc cvac, x11 // dc/cvac
	dc cgvac, x11 // dc/cgvac
	dc cgdvac, x11 // dc/cgdvac
	dc csw, x11 // dc/csw
	dc cgsw, x11 // dc/cgsw
	dc cgdsw, x11 // dc/cgdsw
	dc cvau, x11 // dc/cvau
	dc cvap, x11 // dc/cvap
	dc cgvap, x11 // dc/cgvap
	dc cgdvap, x11 // dc/cgdvap
	dc cvadp, x11 // dc/cvadp
	dc cgvadp, x11 // dc/cgvadp
	dc cgdvadp, x11 // dc/cgdvadp
	dc civac, x11 // dc/civac
	dc cigvac, x11 // dc/cigvac
	dc cigdvac, x11 // dc/cigdvac
	dc cisw, x11 // dc/cisw
	dc cigsw, x11 // dc/cigsw
	dc cigdsw, x11 // dc/cigdsw
	dc cipae, x11 // dc/cipae
	dc cigdpae, x11 // dc/cigdpae
	dc cipapa, x11 // dc/cipapa
	dc cigdpapa, x11 // dc/cigdpapa
	ic ialluis // ic/ialluis
	ic iallu // ic/iallu
	ic ivau, x11 // ic/ivau
	at s1e1r, x11 // at/s1e1r
	at s1e1w, x11 // at/s1e1w
	at s1e0r, x11 // at/s1e0r
	at s1e0w, x11 // at/s1e0w
	at s12e1r, x11 // at/s12e1r
	at s12e1w, x11 // at/s12e1w
	at s12e0r, x11 // at/s12e0r
	at s12e0w, x11 // at/s12e0w
	at s1e2r, x11 // at/s1e2r
	at s1e2w, x11 // at/s1e2w
	at s1e3r, x11 // at/s1e3r
	at s1e3w, x11 // at/s1e3w
	at s1e1rp, x11 // at/s1e1rp
	at s1e1wp, x11 // at/s1e1wp
	tlbi rpaos, x11 // tlbi/rpaos
	tlbi rpalos, x11 // tlbi/rpalos
	tlbi paallos // tlbi/paallos
	tlbi paall // tlbi/paall
	tlbi vmalle1is // tlbi/vmalle1is
	tlbi vmalle1isnxs // tlbi/vmalle1isnxs
	tlbi vmalls12e1is // tlbi/vmalls12e1is
	tlbi vmalls12e1isnxs // tlbi/vmalls12e1isnxs
	tlbi alle2is // tlbi/alle2is
	tlbi alle2isnxs // tlbi/alle2isnxs
	tlbi alle1is // tlbi/alle1is
	tlbi alle1isnxs // tlbi/alle1isnxs
	tlbi vae1is, x11 // tlbi/vae1is
	tlbi vae1isnxs, x11 // tlbi/vae1isnxs
	tlbi vaae1is, x11 // tlbi/vaae1is
	tlbi vaae1isnxs, x11 // tlbi/vaae1isnxs
	tlbi ipas2e1is, x11 // tlbi/ipas2e1is
	tlbi ipas2e1isnxs, x11 // tlbi/ipas2e1isnxs
	tlbi ipas2le1is, x11 // tlbi/ipas2le1is
	tlbi ipas2le1isnxs, x11 // tlbi/ipas2le1isnxs
	tlbi vale1is, x11 // tlbi/vale1is
	tlbi vale1isnxs, x11 // tlbi/vale1isnxs
	tlbi vaale1is, x11 // tlbi/vaale1is
	tlbi vaale1isnxs, x11 // tlbi/vaale1isnxs
	tlbi vae2is, x11 // tlbi/vae2is
	tlbi vae2isnxs, x11 // tlbi/vae2isnxs
	tlbi vale2is, x11 // tlbi/vale2is
	tlbi vale2isnxs, x11 // tlbi/vale2isnxs
	tlbi vmalle1 // tlbi/vmalle1
	tlbi vmalle1nxs // tlbi/vmalle1nxs
	tlbi vmalls12e1 // tlbi/vmalls12e1
	tlbi vmalls12e1nxs // tlbi/vmalls12e1nxs
	tlbi alle2 // tlbi/alle2
	tlbi alle2nxs // tlbi/alle2nxs
	tlbi alle1 // tlbi/alle1
	tlbi alle1nxs // tlbi/alle1nxs
	tlbi alle3 // tlbi/alle3
	tlbi alle3nxs // tlbi/alle3nxs
	tlbi alle3is // tlbi/alle3is
	tlbi alle3isnxs // tlbi/alle3isnxs
	tlbi vae1, x11 // tlbi/vae1
	tlbi vae1nxs, x11 // tlbi/vae1nxs
	tlbi aside1, x11 // tlbi/aside1
	tlbi aside1nxs, x11 // tlbi/aside1nxs
	tlbi vaae1, x11 // tlbi/vaae1
	tlbi vaae1nxs, x11 // tlbi/vaae1nxs
	tlbi aside1is, x11 // tlbi/aside1is
	tlbi aside1isnxs, x11 // tlbi/aside1isnxs
	tlbi ipas2e1, x11 // tlbi/ipas2e1
	tlbi ipas2e1nxs, x11 // tlbi/ipas2e1nxs
	tlbi ipas2le1, x11 // tlbi/ipas2le1
	tlbi ipas2le1nxs, x11 // tlbi/ipas2le1nxs
	tlbi vae2, x11 // tlbi/vae2
	tlbi vae2nxs, x11 // tlbi/vae2nxs
	tlbi vae3, x11 // tlbi/vae3
	tlbi vae3nxs, x11 // tlbi/vae3nxs
	tlbi vae3is, x11 // tlbi/vae3is
	tlbi vae3isnxs, x11 // tlbi/vae3isnxs
	tlbi vale3is, x11 // tlbi/vale3is
	tlbi vale3isnxs, x11 // tlbi/vale3isnxs
	tlbi vale1, x11 // tlbi/vale1
	tlbi vale1nxs, x11 // tlbi/vale1nxs
	tlbi vale2, x11 // tlbi/vale2
	tlbi vale2nxs, x11 // tlbi/vale2nxs
	tlbi vale3, x11 // tlbi/vale3
	tlbi vale3nxs, x11 // tlbi/vale3nxs
	tlbi vaale1, x11 // tlbi/vaale1
	tlbi vaale1nxs, x11 // tlbi/vaale1nxs
	tlbi vmalle1os // tlbi/vmalle1os
	tlbi vmalle1osnxs // tlbi/vmalle1osnxs
	tlbi vmalls12e1os // tlbi/vmalls12e1os
	tlbi vmalls12e1osnxs // tlbi/vmalls12e1osnxs
	tlbi alle2os // tlbi/alle2os
	tlbi alle2osnxs // tlbi/alle2osnxs
	tlbi alle1os // tlbi/alle1os
	tlbi alle1osnxs // tlbi/alle1osnxs
	tlbi vmallws2e1is // tlbi/vmallws2e1is
	tlbi vmallws2e1isnxs // tlbi/vmallws2e1isnxs
	tlbi vmallws2e1os // tlbi/vmallws2e1os
	tlbi vmallws2e1osnxs // tlbi/vmallws2e1osnxs
	tlbi vae1os, x11 // tlbi/vae1os
	tlbi vae1osnxs, x11 // tlbi/vae1osnxs
	tlbi vaae1os, x11 // tlbi/vaae1os
	tlbi vaae1osnxs, x11 // tlbi/vaae1osnxs
	tlbi vale1os, x11 // tlbi/vale1os
	tlbi vale1osnxs, x11 // tlbi/vale1osnxs
	tlbi vaale1os, x11 // tlbi/vaale1os
	tlbi vaale1osnxs, x11 // tlbi/vaale1osnxs
	tlbi ipas2e1os, x11 // tlbi/ipas2e1os
	tlbi ipas2e1osnxs, x11 // tlbi/ipas2e1osnxs
	tlbi ipas2le1os, x11 // tlbi/ipas2le1os
	tlbi ipas2le1osnxs, x11 // tlbi/ipas2le1osnxs
	tlbi vae2os, x11 // tlbi/vae2os
	tlbi vae2osnxs, x11 // tlbi/vae2osnxs
	tlbi vale2os, x11 // tlbi/vale2os
	tlbi vale2osnxs, x11 // tlbi/vale2osnxs
	tlbi rvae1is, x11 // tlbi/rvae1is
	tlbi rvae1isnxs, x11 // tlbi/rvae1isnxs
	tlbi rvaae1is, x11 // tlbi/rvaae1is
	tlbi rvaae1isnxs, x11 // tlbi/rvaae1isnxs
	tlbi rvale1is, x11 // tlbi/rvale1is
	tlbi rvale1isnxs, x11 // tlbi/rvale1isnxs
	tlbi rvaale1is, x11 // tlbi/rvaale1is
	tlbi rvaale1isnxs, x11 // tlbi/rvaale1isnxs
	tlbi rvae1os, x11 // tlbi/rvae1os
	tlbi rvae1osnxs, x11 // tlbi/rvae1osnxs
	tlbi rvaae1os, x11 // tlbi/rvaae1os
	tlbi rvaae1osnxs, x11 // tlbi/rvaae1osnxs
	tlbi rvale1os, x11 // tlbi/rvale1os
	tlbi rvale1osnxs, x11 // tlbi/rvale1osnxs
	tlbi rvaale1os, x11 // tlbi/rvaale1os
	tlbi rvaale1osnxs, x11 // tlbi/rvaale1osnxs
	tlbi ripas2e1is, x11 // tlbi/ripas2e1is
	tlbi ripas2e1isnxs, x11 // tlbi/ripas2e1isnxs
	tlbi ripas2le1is, x11 // tlbi/ripas2le1is
	tlbi ripas2le1isnxs, x11 // tlbi/ripas2le1isnxs
	tlbi ripas2e1os, x11 // tlbi/ripas2e1os
	tlbi ripas2e1osnxs, x11 // tlbi/ripas2e1osnxs
	tlbi ripas2le1os, x11 // tlbi/ripas2le1os
	tlbi ripas2le1osnxs, x11 // tlbi/ripas2le1osnxs
	tlbi rvae2is, x11 // tlbi/rvae2is
	tlbi rvae2isnxs, x11 // tlbi/rvae2isnxs
	tlbi rvale2is, x11 // tlbi/rvale2is
	tlbi rvale2isnxs, x11 // tlbi/rvale2isnxs
	tlbi rvae2os, x11 // tlbi/rvae2os
	tlbi rvae2osnxs, x11 // tlbi/rvae2osnxs
	tlbi rvale2os, x11 // tlbi/rvale2os
	tlbi rvale2osnxs, x11 // tlbi/rvale2osnxs
	tlbi alle3os // tlbi/alle3os
	tlbi alle3osnxs // tlbi/alle3osnxs
	tlbi aside1os, x11 // tlbi/aside1os
	tlbi aside1osnxs, x11 // tlbi/aside1osnxs
	tlbi vae3os, x11 // tlbi/vae3os
	tlbi vae3osnxs, x11 // tlbi/vae3osnxs
	tlbi vale3os, x11 // tlbi/vale3os
	tlbi vale3osnxs, x11 // tlbi/vale3osnxs
	tlbi rvae1, x11 // tlbi/rvae1
	tlbi rvae1nxs, x11 // tlbi/rvae1nxs
	tlbi rvaae1, x11 // tlbi/rvaae1
	tlbi rvaae1nxs, x11 // tlbi/rvaae1nxs
	tlbi rvale1, x11 // tlbi/rvale1
	tlbi rvale1nxs, x11 // tlbi/rvale1nxs
	tlbi rvaale1, x11 // tlbi/rvaale1
	tlbi rvaale1nxs, x11 // tlbi/rvaale1nxs
	tlbi ripas2e1, x11 // tlbi/ripas2e1
	tlbi ripas2e1nxs, x11 // tlbi/ripas2e1nxs
	tlbi ripas2le1, x11 // tlbi/ripas2le1
	tlbi ripas2le1nxs, x11 // tlbi/ripas2le1nxs
	tlbi rvae2, x11 // tlbi/rvae2
	tlbi rvae2nxs, x11 // tlbi/rvae2nxs
	tlbi rvale2, x11 // tlbi/rvale2
	tlbi rvale2nxs, x11 // tlbi/rvale2nxs
	tlbi rvae3, x11 // tlbi/rvae3
	tlbi rvae3nxs, x11 // tlbi/rvae3nxs
	tlbi rvale3, x11 // tlbi/rvale3
	tlbi rvale3nxs, x11 // tlbi/rvale3nxs
	tlbi rvae3is, x11 // tlbi/rvae3is
	tlbi rvae3isnxs, x11 // tlbi/rvae3isnxs
	tlbi rvale3is, x11 // tlbi/rvale3is
	tlbi rvale3isnxs, x11 // tlbi/rvale3isnxs
	tlbi rvae3os, x11 // tlbi/rvae3os
	tlbi rvae3osnxs, x11 // tlbi/rvae3osnxs
	tlbi rvale3os, x11 // tlbi/rvale3os
	tlbi rvale3osnxs, x11 // tlbi/rvale3osnxs
	bti // bti
	bti c // bti/c
	bti j // bti/j
	bti jc // bti/jc
	dgh // dgh
	esb // esb
	psb csync // psb/csync
	tsb csync // tsb/csync
	gcsb dsync // gcsb/dsync
	csdb // csdb
	clrbhb // clrbhb
	chkfeat x16 // chkfeat
	xpaclri // xpaclri
	pacia1716 // pacia1716
	pacib1716 // pacib1716
	autia1716 // autia1716
	autib1716 // autib1716
	paciaz // paciaz
	paciasp // paciasp
	pacibz // pacibz
	pacibsp // pacibsp
	autiaz // autiaz
	autiasp // autiasp
	autibz // autibz
	autibsp // autibsp
	pacia x1, x28 // pacia
	paciza x1 // paciza
	pacib x1, x28 // pacib
	pacizb x1 // pacizb
	pacda x1, x28 // pacda
	pacdza x1 // pacdza
	pacdb x1, x28 // pacdb
	pacdzb x1 // pacdzb
	autia x1, x28 // autia
	autiza x1 // autiza
	autib x1, x28 // autib
	autizb x1 // autizb
	autda x1, x28 // autda
	autdza x1 // autdza
	autdb x1, x28 // autdb
	autdzb x1 // autdzb
	xpaci x1 // xpaci
	xpacd x1 // xpacd
	pacga x0, x30, sp // pacga
	braa x20, sp // braa
	braaz x20 // braaz
	brab x20, sp // brab
	brabz x20 // brabz
	blraa x20, sp // blraa
	blraaz x20 // blraaz
	blrab x20, sp // blrab
	blrabz x20 // blrabz
	retaa // retaa
	retab // retab
	eretaa // eretaa
	eretab // eretab
	ldraa x1, [sp, #-4096] // ldraa/offset
	ldraa x1, [sp, #-4096]! // ldraa/pre
	ldrab x1, [sp, #-4096] // ldrab/offset
	ldrab x1, [sp, #-4096]! // ldrab/pre
	casp w2, w3, w4, w5, [x18] // casp/w
	casp x2, x3, x4, x5, [x18] // casp/x
	caspa w2, w3, w4, w5, [x18] // caspa/w
	caspa x2, x3, x4, x5, [x18] // caspa/x
	caspl w2, w3, w4, w5, [x18] // caspl/w
	caspl x2, x3, x4, x5, [x18] // caspl/x
	caspal w2, w3, w4, w5, [x18] // caspal/w
	caspal x2, x3, x4, x5, [x18] // caspal/x
// AdvSIMD signed and unsigned minima and maxima.
	smin v1.8b, v2.8b, v3.8b // smin/v8b
	smin v1.16b, v2.16b, v3.16b // smin/v16b
	smin v1.4h, v2.4h, v3.4h // smin/v4h
	smin v1.8h, v2.8h, v3.8h // smin/v8h
	smin v1.2s, v2.2s, v3.2s // smin/v2s
	smin v1.4s, v2.4s, v3.4s // smin/v4s
	smax v1.8b, v2.8b, v3.8b // smax/v8b
	smax v1.16b, v2.16b, v3.16b // smax/v16b
	smax v1.4h, v2.4h, v3.4h // smax/v4h
	smax v1.8h, v2.8h, v3.8h // smax/v8h
	smax v1.2s, v2.2s, v3.2s // smax/v2s
	smax v1.4s, v2.4s, v3.4s // smax/v4s
	umin v1.8b, v2.8b, v3.8b // umin/v8b
	umin v1.16b, v2.16b, v3.16b // umin/v16b
	umin v1.4h, v2.4h, v3.4h // umin/v4h
	umin v1.8h, v2.8h, v3.8h // umin/v8h
	umin v1.2s, v2.2s, v3.2s // umin/v2s
	umin v1.4s, v2.4s, v3.4s // umin/v4s
	umax v1.8b, v2.8b, v3.8b // umax/v8b
	umax v1.16b, v2.16b, v3.16b // umax/v16b
	umax v1.4h, v2.4h, v3.4h // umax/v4h
	umax v1.8h, v2.8h, v3.8h // umax/v8h
	umax v1.2s, v2.2s, v3.2s // umax/v2s
	umax v1.4s, v2.4s, v3.4s // umax/v4s
	saddlp v1.8h, v2.16b // saddlp/v8h
	saddlp v1.4s, v2.8h // saddlp/v4s
	saddlp v1.2d, v2.4s // saddlp/v2d
	smull2 v1.8h, v2.16b, v3.16b // smull2/v8h
	smull2 v1.2d, v2.4s, v3.4s // smull2/v2d
	sadalp v1.8h, v2.16b // sadalp/v8h
	sadalp v1.4s, v2.8h // sadalp/v4s
	sadalp v1.2d, v2.4s // sadalp/v2d
	smlal2 v1.8h, v2.16b, v3.16b // smlal2/v8h
	smlal2 v1.4s, v2.8h, v3.8h // smlal2/v4s
	smlal2 v1.2d, v2.4s, v3.4s // smlal2/v2d
	uaddlp v1.2d, v2.4s // uaddlp/v2d
	umull2 v1.8h, v2.16b, v3.16b // umull2/v8h
	umull2 v1.4s, v2.8h, v3.8h // umull2/v4s
	umull2 v1.2d, v2.4s, v3.4s // umull2/v2d
	uadalp v1.8h, v2.16b // uadalp/v8h
	uadalp v1.4s, v2.8h // uadalp/v4s
	uadalp v1.2d, v2.4s // uadalp/v2d
	umlal2 v1.8h, v2.16b, v3.16b // umlal2/v8h
	umlal2 v1.4s, v2.8h, v3.8h // umlal2/v4s
	umlal2 v1.2d, v2.4s, v3.4s // umlal2/v2d
	shrn v1.8b, v2.8h, #5 // shrn/v8b
	shrn v1.4h, v2.4s, #13 // shrn/v4h
	shrn v1.2s, v2.2d, #29 // shrn/v2s
	rshrn v1.8b, v2.8h, #5 // rshrn/v8b
	rshrn v1.4h, v2.4s, #13 // rshrn/v4h
	rshrn v1.2s, v2.2d, #29 // rshrn/v2s
	shrn2 v1.16b, v2.8h, #8 // shrn2/v16b
	shrn2 v1.8h, v2.4s, #16 // shrn2/v8h
	shrn2 v1.4s, v2.2d, #32 // shrn2/v4s
	rshrn2 v1.16b, v2.8h, #8 // rshrn2/v16b
	rshrn2 v1.8h, v2.4s, #16 // rshrn2/v8h
	rshrn2 v1.4s, v2.2d, #32 // rshrn2/v4s
