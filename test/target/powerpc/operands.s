# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
#
# Operand spellings, branch mnemonics, prediction hints, and relocations,
# with the word and the relocation that GNU as -mregnames writes.

	.text
	.globl	global_here
0:
# Registers by name, by number, and without a percent sign.
	add	r3, r4, r5                      # 7c642a14
	add	3, 4, 5                         # 7c642a14
	ADD	%R3, %r4, sp                    # 7c640a14
	fadd	f1, 2, %f31                    # fc22f82a
	cmpw	cr7, r3, r4                    # 7f832000
	cmpwi	1, r3, -1                     # 2c83ffff
	cmplwi	r3, 0xffff                   # 2803ffff
	lwz	r3, -4 (r1)                     # 8061fffc
	stw	r3, 4*2+8(sp)                   # 90610010
	li	r3, 'A'                          # 38600041
	lis	r3, 0x8000                      # 3c608000
	lis	r3, -1                          # 3c60ffff
	ps_mr	f1, f2                        # 10201090
	psq_l	f1, -2048(r3), 1, 7           # e023f800
# Condition register bits.
	cror	4*cr1+eq, gt, 31               # 4cc1fb82
	crclr	6                             # 4cc63182
	crset	4*cr7+so                      # 4ffffa42
	crmove	4*cr2+lt, cr1*4+un           # 4d073b82
	bt	4*cr3+gt, 1f                     # 418d0140
	bf	eq, 1f                           # 4082013c
	bdnzt	4*cr1+lt, 1f                  # 41040138
	bdzf	2, 1f                          # 40420134
# Conditional branches on cr0 and on a named field.
	blt	1f                              # 41800130
	bgt	1f                              # 4181012c
	beq	1f                              # 41820128
	bso	1f                              # 41830124
	bun	1f                              # 41830120
	bge	1f                              # 4080011c
	bnl	1f                              # 40800118
	ble	1f                              # 40810114
	bng	1f                              # 40810110
	bne	1f                              # 4082010c
	bns	1f                              # 40830108
	bnu	1f                              # 40830104
	blt	cr1, 1f                         # 41840100
	bgt	cr2, 1f                         # 418900fc
	beq	cr3, 1f                         # 418e00f8
	bso	cr4, 1f                         # 419300f4
	bun	cr5, 1f                         # 419700f0
	bge	cr6, 1f                         # 409800ec
	bnl	cr7, 1f                         # 409c00e8
	ble	cr1, 1f                         # 408500e4
	bng	cr2, 1f                         # 408900e0
	bne	cr3, 1f                         # 408e00dc
	bns	cr4, 1f                         # 409300d8
	bnu	cr5, 1f                         # 409700d4
# To the link and count registers, with a link, and absolute.
	beqlr                               # 4d820020
	bnelr	cr1                           # 4c860020
	bltlrl                              # 4d800021
	bgectr                              # 4c800420
	bnsctrl	cr6                         # 4c9b0421
	bdnzlr                              # 4e000020
	bdzlrl                              # 4e400021
	bdnzflr	4*cr1+eq                    # 4c060020
	beql	1f                             # 418200b1
	bdnzl	1f                            # 420000ad
	beqa	0x100                          # 41820102
	bnela	cr2, -4                       # 408affff
	ba	0x1000                           # 48001002
	bla	-0x2000000                      # 4a000003
# Without a hint a processor predicts backward branches taken.
	bdnz+	0b                            # 4200ff10
	bdnz-	0b                            # 4220ff0c
	beq+	1f                             # 41a20090
	beq-	1f                             # 4182008c
	bne+	cr1, 0b                        # 4086ff00
	bne-	cr1, 0b                        # 40a6fefc
	beqlr+                              # 4da20020
	beqlr-                              # 4d820020
	bdnzlr+                             # 4e200020
# Traps.
	twlt	r3, r4                         # 7e032008
	twlgei	r3, 5                        # 0ca30005
	tweqi	r3, 0                         # 0c830000
	twui	r3, 1                          # 0fe30001
	twne	r5, r6                         # 7f053008
	trap                                # 7fe00008
# Halves of constants.
	lis	r3, 0x12348000@ha               # 3c601235
	lis	r3, 0x12348000@h                # 3c601234
	addi	r3, r3, 0x12348000@l           # 38638000
	ori	r3, r3, 0x12348000@l            # 60638000
	lwz	r4, 0x7fff@l(r3)                # 80837fff
# Relocations.
	lis	r3, ext@ha                      # 3c600000 R_PPC_ADDR16_HA ext
	addi	r3, r3, ext@l                  # 38630000 R_PPC_ADDR16_LO ext
	lwz	r3, ext+8@l(r3)                 # 80630000 R_PPC_ADDR16_LO ext+8
	lis	r4, ext@h                       # 3c800000 R_PPC_ADDR16_HI ext
	ori	r4, r4, ext@l                   # 60840000 R_PPC_ADDR16_LO ext
	li	r5, ext                          # 38a00000 R_PPC_ADDR16 ext
	bl	ext                              # 48000001 R_PPC_REL24 ext
	b	ext+4                             # 48000000 R_PPC_REL24 ext+4
	ba	ext                              # 48000002 R_PPC_ADDR24 ext
	beq	ext                             # 41820000 R_PPC_REL14 ext
	beq+	ext                            # 41a20000 R_PPC_REL14 ext
	beqa	ext                            # 41820002 R_PPC_ADDR14 ext
	lwz	r3, small@sda21(0)              # 80600000 R_PPC_EMB_SDA21 .sdata+4
	stw	r3, small+4@sda21(r13)          # 906d0000 R_PPC_EMB_SDA21 .sdata+8
	lwz	r3, small@sdarel(r13)           # 806d0000 R_PPC_SDAREL16 small
	lis	r3, 1f@ha                       # 3c600000 R_PPC_ADDR16_HA .text+392
	bl	global_here                      # 48000001 R_PPC_REL24 global_here
	lfs	f1, ext@l(r3)                   # c0230000 R_PPC_ADDR16_LO ext
1:
global_here:
	nop                                 # 60000000
	.word	1, 2                         # 00010002

	.section .sdata,"aw"
	.long	0
small:
	.long	1, 2
