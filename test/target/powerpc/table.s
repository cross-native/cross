# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# One statement for each form of the shipped instruction table, with its
# entry name and the word that GNU as encodes.

	.text
	add	%r0, %r5, %r31                          # add: 7c05fa14
	add.	%r9, %r0, %r31                         # add.: 7d20fa15
	addo	%r10, %r0, %r0                         # addo: 7d400614
	addo.	%r0, %r14, %r0                        # addo.: 7c0e0615
	addc	%r10, %r30, %r31                       # addc: 7d5ef814
	addc.	%r0, %r1, %r0                         # addc.: 7c010015
	addco	%r0, %r7, %r7                         # addco: 7c073c14
	addco.	%r5, %r31, %r31                      # addco.: 7cbffc15
	adde	%r12, %r26, %r0                        # adde: 7d9a0114
	adde.	%r0, %r0, %r0                         # adde.: 7c000115
	addeo	%r30, %r0, %r0                        # addeo: 7fc00514
	addeo.	%r31, %r31, %r31                     # addeo.: 7ffffd15
	addme	%r0, %r24                             # addme: 7c1801d4
	addme.	%r31, %r0                            # addme.: 7fe001d5
	addmeo	%r31, %r5                            # addmeo: 7fe505d4
	addmeo.	%r31, %r0                           # addmeo.: 7fe005d5
	addze	%r0, %r17                             # addze: 7c110194
	addze.	%r13, %r0                            # addze.: 7da00195
	addzeo	%r0, %r31                            # addzeo: 7c1f0594
	addzeo.	%r0, %r31                           # addzeo.: 7c1f0595
	subf	%r30, %r31, %r31                       # subf: 7fdff850
	subf.	%r16, %r31, %r31                      # subf.: 7e1ff851
	subfo	%r0, %r0, %r0                         # subfo: 7c000450
	subfo.	%r5, %r0, %r27                       # subfo.: 7ca0dc51
	subfc	%r0, %r0, %r0                         # subfc: 7c000010
	subfc.	%r0, %r21, %r13                      # subfc.: 7c156811
	subfco	%r8, %r23, %r28                      # subfco: 7d17e410
	subfco.	%r31, %r0, %r31                     # subfco.: 7fe0fc11
	subfe	%r0, %r20, %r20                       # subfe: 7c14a110
	subfe.	%r0, %r0, %r31                       # subfe.: 7c00f911
	subfeo	%r0, %r12, %r4                       # subfeo: 7c0c2510
	subfeo.	%r0, %r31, %r0                      # subfeo.: 7c1f0511
	subfme	%r0, %r31                            # subfme: 7c1f01d0
	subfme.	%r31, %r0                           # subfme.: 7fe001d1
	subfmeo	%r31, %r4                           # subfmeo: 7fe405d0
	subfmeo.	%r31, %r31                         # subfmeo.: 7fff05d1
	subfze	%r31, %r31                           # subfze: 7fff0190
	subfze.	%r8, %r31                           # subfze.: 7d1f0191
	subfzeo	%r31, %r20                          # subfzeo: 7ff40590
	subfzeo.	%r31, %r20                         # subfzeo.: 7ff40591
	neg	%r0, %r31                               # neg: 7c1f00d0
	neg.	%r31, %r20                             # neg.: 7ff400d1
	nego	%r0, %r31                              # nego: 7c1f04d0
	nego.	%r30, %r31                            # nego.: 7fdf04d1
	mullw	%r31, %r19, %r16                      # mullw: 7ff381d6
	mullw.	%r31, %r2, %r18                      # mullw.: 7fe291d7
	mullwo	%r17, %r31, %r31                     # mullwo: 7e3ffdd6
	mullwo.	%r0, %r31, %r31                     # mullwo.: 7c1ffdd7
	divw	%r0, %r0, %r31                         # divw: 7c00fbd6
	divw.	%r31, %r0, %r15                       # divw.: 7fe07bd7
	divwo	%r23, %r18, %r31                      # divwo: 7ef2ffd6
	divwo.	%r31, %r14, %r5                      # divwo.: 7fee2fd7
	divwu	%r21, %r11, %r31                      # divwu: 7eabfb96
	divwu.	%r7, %r0, %r0                        # divwu.: 7ce00397
	divwuo	%r31, %r10, %r17                     # divwuo: 7fea8f96
	divwuo.	%r0, %r31, %r0                      # divwuo.: 7c1f0797
	mulhw	%r31, %r31, %r31                      # mulhw: 7ffff896
	mulhw.	%r15, %r0, %r25                      # mulhw.: 7de0c897
	mulhwu	%r0, %r0, %r10                       # mulhwu: 7c005016
	mulhwu.	%r31, %r18, %r5                     # mulhwu.: 7ff22817
	addi	%r0, %r31, 32767                       # addi: 381f7fff
	addis	%r0, %r1, 65535                       # addis: 3c01ffff
	addic	%r31, %r26, 32767                     # addic: 33fa7fff
	addic.	%r31, %r0, -32768                    # addic.: 37e08000
	subfic	%r9, %r31, -32768                    # subfic: 213f8000
	mulli	%r0, %r1, 32767                       # mulli: 1c017fff
	li	%r16, 32767                              # li: 3a007fff
	lis	%r10, -32768                            # lis: 3d408000
	la	%r0, -32768(%r19)                        # la: 38138000
	subi	%r31, %r31, 32768                      # subi: 3bff8000
	subis	%r0, %r1, 32768                       # subis: 3c018000
	subic	%r0, %r19, -32767                     # subic: 30137fff
	subic.	%r22, %r10, -32767                   # subic.: 36ca7fff
	sub	%r31, %r0, %r0                          # sub: 7fe00050
	sub.	%r31, %r9, %r0                         # sub.: 7fe04851
	subc	%r31, %r31, %r23                       # subc: 7ff7f810
	subc.	%r2, %r0, %r31                        # subc.: 7c5f0011
	cmpwi	%cr1, %r31, 16128                     # cmpwi: 2c9f3f00
	cmpwi	%r20, 32767                           # cmpwi/cr0: 2c147fff
	cmplwi	%cr0, %r0, 18075                     # cmplwi: 2800469b
	cmplwi	%r2, 10270                           # cmplwi/cr0: 2802281e
	cmpw	%cr0, %r31, %r17                       # cmpw: 7c1f8800
	cmpw	%r0, %r0                               # cmpw/cr0: 7c000000
	cmplw	%cr7, %r27, %r0                       # cmplw: 7f9b0040
	cmplw	%r31, %r31                            # cmplw/cr0: 7c1ff840
	and	%r31, %r0, %r0                          # and: 7c1f0038
	and.	%r31, %r3, %r31                        # and.: 7c7ff839
	andc	%r0, %r19, %r4                         # andc: 7e602078
	andc.	%r9, %r7, %r31                        # andc.: 7ce9f879
	or	%r0, %r11, %r31                          # or: 7d60fb78
	or.	%r31, %r0, %r0                          # or.: 7c1f0379
	orc	%r31, %r31, %r20                        # orc: 7fffa338
	orc.	%r8, %r31, %r31                        # orc.: 7fe8fb39
	xor	%r9, %r0, %r0                           # xor: 7c090278
	xor.	%r0, %r24, %r0                         # xor.: 7f000279
	nand	%r0, %r14, %r0                         # nand: 7dc003b8
	nand.	%r31, %r26, %r31                      # nand.: 7f5ffbb9
	nor	%r9, %r31, %r0                          # nor: 7fe900f8
	nor.	%r0, %r15, %r24                        # nor.: 7de0c0f9
	eqv	%r31, %r29, %r31                        # eqv: 7fbffa38
	eqv.	%r16, %r31, %r0                        # eqv.: 7ff00239
	slw	%r31, %r31, %r0                         # slw: 7fff0030
	slw.	%r0, %r12, %r25                        # slw.: 7d80c831
	srw	%r0, %r0, %r0                           # srw: 7c000430
	srw.	%r31, %r0, %r23                        # srw.: 7c1fbc31
	sraw	%r31, %r21, %r10                       # sraw: 7ebf5630
	sraw.	%r0, %r0, %r17                        # sraw.: 7c008e31
	srawi	%r0, %r31, 0                          # srawi: 7fe00670
	srawi.	%r19, %r17, 0                        # srawi.: 7e330671
	cntlzw	%r0, %r31                            # cntlzw: 7fe00034
	cntlzw.	%r31, %r0                           # cntlzw.: 7c1f0035
	extsb	%r9, %r0                              # extsb: 7c090774
	extsb.	%r14, %r22                           # extsb.: 7ece0775
	extsh	%r31, %r0                             # extsh: 7c1f0734
	extsh.	%r31, %r0                            # extsh.: 7c1f0735
	ori	%r15, %r0, 65535                        # ori: 600fffff
	oris	%r31, %r31, 0                          # oris: 67ff0000
	xori	%r0, %r11, 0                           # xori: 69600000
	xoris	%r31, %r31, 0                         # xoris: 6fff0000
	andi.	%r31, %r0, 0                          # andi.: 701f0000
	andis.	%r5, %r31, 65535                     # andis.: 77e5ffff
	nop                                         # nop: 60000000
	mr	%r14, %r18                               # mr: 7e4e9378
	mr.	%r31, %r0                               # mr.: 7c1f0379
	not	%r0, %r31                               # not: 7fe0f8f8
	not.	%r21, %r31                             # not.: 7ff5f8f9
	rlwinm	%r20, %r18, 0, 31, 16                # rlwinm: 565407e0
	rlwinm.	%r31, %r31, 28, 0, 31               # rlwinm.: 57ffe03f
	rlwnm	%r0, %r0, %r0, 0, 0                   # rlwnm: 5c000000
	rlwnm.	%r8, %r31, %r0, 31, 31               # rlwnm.: 5fe807ff
	rlwimi	%r0, %r31, 0, 31, 6                  # rlwimi: 53e007cc
	rlwimi.	%r0, %r31, 0, 0, 18                 # rlwimi.: 53e00025
	slwi	%r31, %r0, 0                           # slwi: 541f003e
	slwi.	%r0, %r0, 31                          # slwi.: 5400f801
	srwi	%r0, %r0, 0                            # srwi: 5400003e
	srwi.	%r0, %r0, 26                          # srwi.: 540036bf
	rotlwi	%r31, %r2, 11                        # rotlwi: 545f583e
	rotlwi.	%r31, %r8, 31                       # rotlwi.: 551ff83f
	rotrwi	%r31, %r31, 23                       # rotrwi: 57ff483e
	rotrwi.	%r15, %r2, 31                       # rotrwi.: 544f083f
	clrlwi	%r30, %r0, 27                        # clrlwi: 541e06fe
	clrlwi.	%r0, %r31, 0                        # clrlwi.: 57e0003f
	clrrwi	%r31, %r0, 0                         # clrrwi: 541f003e
	clrrwi.	%r0, %r0, 0                         # clrrwi.: 5400003f
	clrlslwi	%r31, %r4, 31, 31                  # clrlslwi: 549ff800
	clrlslwi.	%r15, %r0, 0, 0                   # clrlslwi.: 540f003f
	extlwi	%r31, %r0, 11, 31                    # extlwi: 541ff814
	extlwi.	%r31, %r7, 3, 31                    # extlwi.: 54fff805
	extrwi	%r8, %r31, 1, 0                      # extrwi: 57e80ffe
	extrwi.	%r0, %r0, 10, 0                     # extrwi.: 540055bf
	extrwi	%r0, %r0, 1, 31                      # extrwi/low: 540007fe
	extrwi.	%r31, %r0, 1, 31                    # extrwi/low.: 541f07ff
	rotlw	%r0, %r3, %r6                         # rotlw: 5c60303e
	rotlw.	%r0, %r0, %r0                        # rotlw.: 5c00003f
	inslwi	%r21, %r15, 1, 27                    # inslwi: 51f52ef6
	inslwi.	%r0, %r4, 1, 31                     # inslwi.: 50800fff
	insrwi	%r0, %r0, 1, 31                      # insrwi: 500007fe
	insrwi.	%r31, %r31, 1, 0                    # insrwi.: 53fff801
	lwz	%r31, 32767(%r18)                       # lwz: 83f27fff
	lwzu	%r31, -32768(%r21)                     # lwzu: 87f58000
	lbz	%r0, 32767(%r31)                        # lbz: 881f7fff
	lbzu	%r0, 32767(%r2)                        # lbzu: 8c027fff
	stw	%r31, 32767(%r9)                        # stw: 93e97fff
	stwu	%r26, -32768(%r31)                     # stwu: 975f8000
	stb	%r31, 21906(%r9)                        # stb: 9be95592
	stbu	%r12, 32767(%r21)                      # stbu: 9d957fff
	lhz	%r0, -32768(%r18)                       # lhz: a0128000
	lhzu	%r31, 32767(%r18)                      # lhzu: a7f27fff
	lha	%r31, -32768(%r30)                      # lha: abfe8000
	lhau	%r4, -11493(%r28)                      # lhau: ac9cd31b
	sth	%r0, 12118(%r10)                        # sth: b00a2f56
	sthu	%r0, -32768(%r12)                      # sthu: b40c8000
	lwzx	%r31, %r24, %r7                        # lwzx: 7ff8382e
	lwzux	%r7, %r12, %r0                        # lwzux: 7cec006e
	lbzx	%r31, %r31, %r0                        # lbzx: 7fff00ae
	lbzux	%r0, %r3, %r0                         # lbzux: 7c0300ee
	stwx	%r0, %r1, %r31                         # stwx: 7c01f92e
	stwux	%r8, %r31, %r31                       # stwux: 7d1ff96e
	stbx	%r0, %r1, %r0                          # stbx: 7c0101ae
	stbux	%r5, %r31, %r28                       # stbux: 7cbfe1ee
	lhzx	%r0, %r31, %r0                         # lhzx: 7c1f022e
	lhzux	%r31, %r22, %r7                       # lhzux: 7ff63a6e
	lhax	%r31, %r13, %r4                        # lhax: 7fed22ae
	lhaux	%r31, %r27, %r15                      # lhaux: 7ffb7aee
	sthx	%r0, %r31, %r15                        # sthx: 7c1f7b2e
	sthux	%r31, %r3, %r0                        # sthux: 7fe3036e
	lwbrx	%r31, %r2, %r6                        # lwbrx: 7fe2342c
	stwbrx	%r0, %r1, %r0                        # stwbrx: 7c01052c
	lhbrx	%r31, %r1, %r17                       # lhbrx: 7fe18e2c
	sthbrx	%r31, %r31, %r0                      # sthbrx: 7fff072c
	lmw	%r27, 32767(%r9)                        # lmw: bb697fff
	stmw	%r20, 32767(%r29)                      # stmw: be9d7fff
	lswi	%r14, %r1, 32                          # lswi: 7dc104aa
	stswi	%r27, %r31, 1                         # stswi: 7f7f0daa
	lswx	%r19, %r1, %r0                         # lswx: 7e61042a
	stswx	%r31, %r11, %r0                       # stswx: 7feb052a
	lwarx	%r31, %r31, %r23                      # lwarx: 7fffb828
	stwcx.	%r0, %r31, %r19                      # stwcx.: 7c1f992d
	lfs	%f13, 32767(%r8)                        # lfs: c1a87fff
	lfsu	%f0, 32767(%r23)                       # lfsu: c4177fff
	lfd	%f31, 27599(%r12)                       # lfd: cbec6bcf
	lfdu	%f3, 19574(%r4)                        # lfdu: cc644c76
	stfs	%f0, -32768(%r25)                      # stfs: d0198000
	stfsu	%f25, 11473(%r31)                     # stfsu: d73f2cd1
	stfd	%f0, 32767(%r3)                        # stfd: d8037fff
	stfdu	%f31, -27418(%r1)                     # stfdu: dfe194e6
	lfsx	%f31, %r31, %r31                       # lfsx: 7ffffc2e
	lfsux	%f31, %r7, %r0                        # lfsux: 7fe7046e
	lfdx	%f31, %r10, %r31                       # lfdx: 7feafcae
	lfdux	%f0, %r31, %r31                       # lfdux: 7c1ffcee
	stfsx	%f31, %r1, %r24                       # stfsx: 7fe1c52e
	stfsux	%f31, %r10, %r0                      # stfsux: 7fea056e
	stfdx	%f31, %r6, %r13                       # stfdx: 7fe66dae
	stfdux	%f0, %r23, %r22                      # stfdux: 7c17b5ee
	stfiwx	%f0, %r13, %r0                       # stfiwx: 7c0d07ae
	fadd	%f0, %f31, %f11                        # fadd: fc1f582a
	fadd.	%f0, %f31, %f0                        # fadd.: fc1f002b
	fadds	%f6, %f0, %f16                        # fadds: ecc0802a
	fadds.	%f6, %f31, %f0                       # fadds.: ecdf002b
	fsub	%f7, %f14, %f31                        # fsub: fceef828
	fsub.	%f0, %f31, %f31                       # fsub.: fc1ff829
	fsubs	%f17, %f3, %f0                        # fsubs: ee230028
	fsubs.	%f8, %f9, %f31                       # fsubs.: ed09f829
	fmul	%f1, %f0, %f31                         # fmul: fc2007f2
	fmul.	%f0, %f0, %f0                         # fmul.: fc000033
	fmuls	%f31, %f0, %f13                       # fmuls: efe00372
	fmuls.	%f26, %f31, %f0                      # fmuls.: ef5f0033
	fdiv	%f0, %f31, %f0                         # fdiv: fc1f0024
	fdiv.	%f31, %f31, %f14                      # fdiv.: ffff7025
	fdivs	%f17, %f31, %f2                       # fdivs: ee3f1024
	fdivs.	%f29, %f0, %f0                       # fdivs.: efa00025
	fmadd	%f0, %f0, %f0, %f31                   # fmadd: fc00f83a
	fmadd.	%f31, %f0, %f0, %f31                 # fmadd.: ffe0f83b
	fmadds	%f0, %f31, %f0, %f0                  # fmadds: ec1f003a
	fmadds.	%f31, %f0, %f31, %f0                # fmadds.: efe007fb
	fmsub	%f31, %f0, %f0, %f31                  # fmsub: ffe0f838
	fmsub.	%f0, %f31, %f0, %f31                 # fmsub.: fc1ff839
	fmsubs	%f0, %f0, %f31, %f16                 # fmsubs: ec0087f8
	fmsubs.	%f31, %f0, %f0, %f27                # fmsubs.: efe0d839
	fnmadd	%f0, %f0, %f7, %f31                  # fnmadd: fc00f9fe
	fnmadd.	%f15, %f9, %f0, %f0                 # fnmadd.: fde9003f
	fnmadds	%f2, %f22, %f31, %f22               # fnmadds: ec56b7fe
	fnmadds.	%f31, %f31, %f27, %f0              # fnmadds.: efff06ff
	fnmsub	%f0, %f11, %f31, %f0                 # fnmsub: fc0b07fc
	fnmsub.	%f8, %f0, %f31, %f0                 # fnmsub.: fd0007fd
	fnmsubs	%f31, %f0, %f23, %f31               # fnmsubs: efe0fdfc
	fnmsubs.	%f17, %f31, %f13, %f0              # fnmsubs.: ee3f037d
	fres	%f0, %f31                              # fres: ec00f830
	fres.	%f31, %f0                             # fres.: efe00031
	frsqrte	%f0, %f3                            # frsqrte: fc001834
	frsqrte.	%f3, %f25                          # frsqrte.: fc60c835
	fsel	%f0, %f18, %f31, %f17                  # fsel: fc128fee
	fsel.	%f0, %f18, %f31, %f15                 # fsel.: fc127fef
	fmr	%f31, %f31                              # fmr: ffe0f890
	fmr.	%f0, %f0                               # fmr.: fc000091
	fneg	%f24, %f4                              # fneg: ff002050
	fneg.	%f0, %f0                              # fneg.: fc000051
	fabs	%f31, %f21                             # fabs: ffe0aa10
	fabs.	%f31, %f31                            # fabs.: ffe0fa11
	fnabs	%f0, %f31                             # fnabs: fc00f910
	fnabs.	%f31, %f0                            # fnabs.: ffe00111
	frsp	%f17, %f31                             # frsp: fe20f818
	frsp.	%f15, %f31                            # frsp.: fde0f819
	fctiw	%f31, %f0                             # fctiw: ffe0001c
	fctiw.	%f31, %f0                            # fctiw.: ffe0001d
	fctiwz	%f0, %f31                            # fctiwz: fc00f81e
	fctiwz.	%f0, %f31                           # fctiwz.: fc00f81f
	fcmpu	%cr0, %f31, %f19                      # fcmpu: fc1f9800
	fcmpo	%cr0, %f20, %f31                      # fcmpo: fc14f840
	mffs	%f31                                   # mffs: ffe0048e
	mffs.	%f15                                  # mffs.: fde0048f
	mtfsf	255, %f27                             # mtfsf: fdfedd8e
	mtfsf.	255, %f0                             # mtfsf.: fdfe058f
	mtfsfi	7, 0                                 # mtfsfi: ff80010c
	mtfsfi.	0, 15                               # mtfsfi.: fc00f10d
	mtfsb0	0                                    # mtfsb0: fc00008c
	mtfsb0.	31                                  # mtfsb0.: ffe0008d
	mtfsb1	0                                    # mtfsb1: fc00004c
	mtfsb1.	31                                  # mtfsb1.: ffe0004d
	mcrfs	%cr0, 0                               # mcrfs: fc000080
	ps_add	%f25, %f31, %f0                      # ps_add: 133f002a
	ps_add.	%f31, %f31, %f7                     # ps_add.: 13ff382b
	ps_sub	%f31, %f31, %f3                      # ps_sub: 13ff1828
	ps_sub.	%f0, %f31, %f0                      # ps_sub.: 101f0029
	ps_mul	%f31, %f0, %f23                      # ps_mul: 13e005f2
	ps_mul.	%f0, %f31, %f8                      # ps_mul.: 101f0233
	ps_muls0	%f31, %f31, %f2                    # ps_muls0: 13ff0098
	ps_muls0.	%f2, %f9, %f25                    # ps_muls0.: 10490659
	ps_muls1	%f0, %f24, %f10                    # ps_muls1: 1018029a
	ps_muls1.	%f0, %f0, %f0                     # ps_muls1.: 1000001b
	ps_madd	%f26, %f0, %f0, %f6                 # ps_madd: 1340303a
	ps_madd.	%f0, %f0, %f31, %f31               # ps_madd.: 1000fffb
	ps_msub	%f26, %f31, %f31, %f31              # ps_msub: 135ffff8
	ps_msub.	%f0, %f31, %f31, %f0               # ps_msub.: 101f07f9
	ps_nmadd	%f21, %f0, %f10, %f31              # ps_nmadd: 12a0fabe
	ps_nmadd.	%f31, %f30, %f31, %f27            # ps_nmadd.: 13fedfff
	ps_nmsub	%f31, %f27, %f0, %f0               # ps_nmsub: 13fb003c
	ps_nmsub.	%f0, %f29, %f31, %f31             # ps_nmsub.: 101dfffd
	ps_madds0	%f31, %f0, %f0, %f27              # ps_madds0: 13e0d81c
	ps_madds0.	%f0, %f12, %f3, %f31             # ps_madds0.: 100cf8dd
	ps_madds1	%f0, %f31, %f31, %f5              # ps_madds1: 101f2fde
	ps_madds1.	%f22, %f31, %f31, %f31           # ps_madds1.: 12dfffdf
	ps_sum0	%f0, %f0, %f31, %f31                # ps_sum0: 1000ffd4
	ps_sum0.	%f0, %f0, %f0, %f31                # ps_sum0.: 1000f815
	ps_sum1	%f14, %f24, %f0, %f0                # ps_sum1: 11d80016
	ps_sum1.	%f0, %f0, %f0, %f0                 # ps_sum1.: 10000017
	ps_sel	%f0, %f11, %f31, %f0                 # ps_sel: 100b07ee
	ps_sel.	%f11, %f31, %f31, %f23              # ps_sel.: 117fbfef
	ps_div	%f0, %f9, %f31                       # ps_div: 1009f824
	ps_div.	%f12, %f0, %f0                      # ps_div.: 11800025
	ps_res	%f0, %f14                            # ps_res: 10007030
	ps_res.	%f0, %f26                           # ps_res.: 1000d031
	ps_rsqrte	%f0, %f24                         # ps_rsqrte: 1000c034
	ps_rsqrte.	%f31, %f31                       # ps_rsqrte.: 13e0f835
	ps_mr	%f24, %f31                            # ps_mr: 1300f890
	ps_mr.	%f31, %f31                           # ps_mr.: 13e0f891
	ps_neg	%f0, %f13                            # ps_neg: 10006850
	ps_neg.	%f30, %f0                           # ps_neg.: 13c00051
	ps_abs	%f0, %f0                             # ps_abs: 10000210
	ps_abs.	%f0, %f31                           # ps_abs.: 1000fa11
	ps_nabs	%f0, %f24                           # ps_nabs: 1000c110
	ps_nabs.	%f31, %f31                         # ps_nabs.: 13e0f911
	ps_merge00	%f22, %f12, %f12                 # ps_merge00: 12cc6420
	ps_merge00.	%f31, %f0, %f18                 # ps_merge00.: 13e09421
	ps_merge01	%f31, %f8, %f31                  # ps_merge01: 13e8fc60
	ps_merge01.	%f0, %f14, %f31                 # ps_merge01.: 100efc61
	ps_merge10	%f0, %f2, %f0                    # ps_merge10: 100204a0
	ps_merge10.	%f0, %f11, %f0                  # ps_merge10.: 100b04a1
	ps_merge11	%f31, %f31, %f21                 # ps_merge11: 13fface0
	ps_merge11.	%f31, %f0, %f0                  # ps_merge11.: 13e004e1
	ps_cmpu0	%cr0, %f0, %f31                    # ps_cmpu0: 1000f800
	ps_cmpo0	%cr0, %f31, %f0                    # ps_cmpo0: 101f0040
	ps_cmpu1	%cr0, %f0, %f0                     # ps_cmpu1: 10000080
	ps_cmpo1	%cr6, %f0, %f30                    # ps_cmpo1: 1300f0c0
	psq_l	%f31, -2048(%r31), 1, 7               # psq_l: e3fff800
	psq_lu	%f0, 2047(%r20), 0, 0                # psq_lu: e41407ff
	psq_st	%f31, 2047(%r6), 0, 7                # psq_st: f3e677ff
	psq_stu	%f0, -80(%r12), 1, 7                # psq_stu: f40cffb0
	psq_lx	%f14, %r31, %r0, 1, 0                # psq_lx: 11df040c
	psq_stx	%f31, %r1, %r31, 0, 0               # psq_stx: 13e1f80e
	psq_lux	%f13, %r28, %r31, 1, 0              # psq_lux: 11bcfc4c
	psq_stux	%f31, %r31, %r20, 0, 0             # psq_stux: 13ffa04e
	b	.+16472968                                # b: 48fb5b88
	ba	7068808                                  # ba: 486bdc8a
	bl	.+6276652                                # bl: 485fc62d
	bla	13995584                                # bla: 48d58e43
	bc	8, 31, .+10604                           # bc: 411f296c
	bca	12, 31, -32476                          # bca: 419f8126
	bcl	4, 31, .-6768                           # bcl: 409fe591
	bcla	4, 31, 27304                           # bcla: 409f6aab
	bclr	12, 31                                 # bclr: 4d9f0020
	bclrl	16, 31                                # bclrl: 4e1f0021
	bcctr	12, 19                                # bcctr: 4d930420
	bcctrl	12, 31                               # bcctrl: 4d9f0421
	blr                                         # blr: 4e800020
	blrl                                        # blrl: 4e800021
	bctr                                        # bctr: 4e800420
	bctrl                                       # bctrl: 4e800421
	crand	0, 31, 31                             # crand: 4c1ffa02
	crandc	0, 23, 31                            # crandc: 4c17f902
	creqv	19, 31, 31                            # creqv: 4e7ffa42
	crnand	31, 0, 31                            # crnand: 4fe0f9c2
	crnor	0, 0, 31                              # crnor: 4c00f842
	cror	28, 0, 31                              # cror: 4f80fb82
	crorc	27, 31, 31                            # crorc: 4f7ffb42
	crxor	0, 6, 0                               # crxor: 4c060182
	crset	31                                    # crset: 4ffffa42
	crclr	0                                     # crclr: 4c000182
	crmove	31, 19                               # crmove: 4ff39b82
	crnot	29, 31                                # crnot: 4fbff842
	mcrf	%cr2, %cr2                             # mcrf: 4d080000
	mcrxr	%cr3                                  # mcrxr: 7d800400
	mfcr	%r31                                   # mfcr: 7fe00026
	mtcrf	255, %r29                             # mtcrf: 7faff120
	mtcr	%r30                                   # mtcr: 7fcff120
	tw	0, %r31, %r22                            # tw: 7c1fb008
	twi	31, %r2, 32767                          # twi: 0fe27fff
	trap                                        # trap: 7fe00008
	sc                                          # sc: 44000002
	rfi                                         # rfi: 4c000064
	sync                                        # sync: 7c0004ac
	eieio                                       # eieio: 7c0006ac
	isync                                       # isync: 4c00012c
	dcbst	%r1, %r0                              # dcbst: 7c01006c
	dcbf	%r24, %r31                             # dcbf: 7c18f8ac
	dcbt	%r31, %r31                             # dcbt: 7c1ffa2c
	dcbtst	%r15, %r0                            # dcbtst: 7c0f01ec
	dcbi	%r21, %r31                             # dcbi: 7c15fbac
	dcbz	%r1, %r0                               # dcbz: 7c0107ec
	icbi	%r1, %r21                              # icbi: 7c01afac
	dcbz_l	%r1, %r0                             # dcbz_l: 100107ec
	eciwx	%r0, %r1, %r0                         # eciwx: 7c01026c
	ecowx	%r31, %r31, %r11                      # ecowx: 7fff5b6c
	tlbie	%r0                                   # tlbie: 7c000264
	tlbsync                                     # tlbsync: 7c00046c
	mfspr	%r0, 1023                             # mfspr: 7c1ffaa6
	mtspr	0, %r3                                # mtspr: 7c6003a6
	mftb	%r0, 268                               # mftb: 7c0c42e6
	mftbl	%r31                                  # mftbl: 7fec42e6
	mftbu	%r0                                   # mftbu: 7c0d42e6
	mfxer	%r6                                   # mfxer: 7cc102a6
	mtxer	%r31                                  # mtxer: 7fe103a6
	mflr	%r31                                   # mflr: 7fe802a6
	mtlr	%r0                                    # mtlr: 7c0803a6
	mfctr	%r0                                   # mfctr: 7c0902a6
	mtctr	%r0                                   # mtctr: 7c0903a6
	mfdsisr	%r31                                # mfdsisr: 7ff202a6
	mtdsisr	%r0                                 # mtdsisr: 7c1203a6
	mfdar	%r26                                  # mfdar: 7f5302a6
	mtdar	%r0                                   # mtdar: 7c1303a6
	mfdec	%r8                                   # mfdec: 7d1602a6
	mtdec	%r31                                  # mtdec: 7ff603a6
	mfsdr1	%r0                                  # mfsdr1: 7c1902a6
	mtsdr1	%r16                                 # mtsdr1: 7e1903a6
	mfsrr0	%r0                                  # mfsrr0: 7c1a02a6
	mtsrr0	%r31                                 # mtsrr0: 7ffa03a6
	mfsrr1	%r0                                  # mfsrr1: 7c1b02a6
	mtsrr1	%r0                                  # mtsrr1: 7c1b03a6
	mfear	%r3                                   # mfear: 7c7a42a6
	mtear	%r0                                   # mtear: 7c1a43a6
	mfsprg0	%r31                                # mfsprg0: 7ff042a6
	mtsprg0	%r4                                 # mtsprg0: 7c9043a6
	mfsprg1	%r0                                 # mfsprg1: 7c1142a6
	mtsprg1	%r31                                # mtsprg1: 7ff143a6
	mfsprg2	%r0                                 # mfsprg2: 7c1242a6
	mtsprg2	%r0                                 # mtsprg2: 7c1243a6
	mfsprg3	%r27                                # mfsprg3: 7f7342a6
	mtsprg3	%r0                                 # mtsprg3: 7c1343a6
	mttbl	%r0                                   # mttbl: 7c1c43a6
	mttbu	%r0                                   # mttbu: 7c1d43a6
	mfpvr	%r0                                   # mfpvr: 7c1f42a6
	mfgqr	%r0, 1                                # mfgqr: 7c11e2a6
	mtgqr	7, %r0                                # mtgqr: 7c17e3a6
	mfmsr	%r31                                  # mfmsr: 7fe000a6
	mtmsr	%r31                                  # mtmsr: 7fe00124
	mfsr	%r16, 15                               # mfsr: 7e0f04a6
	mtsr	15, %r20                               # mtsr: 7e8f01a4
	mfsrin	%r31, %r31                           # mfsrin: 7fe0fd26
	mtsrin	%r0, %r20                            # mtsrin: 7c00a1e4
