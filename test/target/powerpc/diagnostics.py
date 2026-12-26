#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""diagnostics.py AS LD WORK: what the PowerPC assembler and linker reject.
Each line of an assembler case ends in `# COLUMN: MESSAGE`; a linker case
names its messages."""
import re
import subprocess
import sys
from pathlib import Path

assembler, linker, work = sys.argv[1], sys.argv[2], Path(sys.argv[3])
work.mkdir(parents=True, exist_ok=True)
wrong = []

ASSEMBLER = {
    "registers -march=750": r"""
lwzu 3, 4(3)       # 9: 'lwzu' cannot load into its update register
lhau 4, 2(4)       # 9: 'lhau' cannot load into its update register
lwzux 5, 0, 6      # 10: the operands of 'lwzux' must satisfy ra != 0
lbzux 5, 5, 6      # 10: the operands of 'lbzux' must satisfy rd-ra != 0
stwux 3, 0, 5      # 10: the operands of 'stwux' must satisfy ra != 0
lfdux 3, 0, 5      # 10: the operands of 'lfdux' must satisfy ra != 0
lmw 4, 0(6)        # 8: 'lmw' loads its base register
lswi 7, 8, 5       # 9: 'lswi' loads its base register
lswi 31, 1, 9      # 10: 'lswi' loads its base register
lswx 4, 4, 5       # 9: the operands of 'lswx' must satisfy rd-ra != 0
lswx 4, 5, 4       # 12: the operands of 'lswx' must satisfy rd-rb != 0
stwu 1, -16(1)
lfdu 3, 8(3)
lwzux 4, 5, 4
lmw 6, 0(5)
lswi 7, 8, 4
lswi 31, 1, 8
""",
    "branches -march=750": r"""
bcctr 16, 0        # 7: 'bcctr' cannot decrement the count register
bcctrl 0, 0        # 8: 'bcctrl' cannot decrement the count register
bclr 6, 0          # 6: invalid branch option for 'bclr'
bc 21, 0, 0        # 4: invalid branch option for 'bc'
bcctr 4, 1
bcctrl 20, 0
bclr 16, 0
""",
    "operands -march=750": r"""
	addi	3, 4, 32768		# 13: immediate 32768 is out of range [-32768, 32767]
	ori	3, 4, -1		# 12: immediate -1 is out of range [0, 65535]
	lis	3, 65536		# 9: immediate 65536 is out of range [-32768, 65535]
	addi	3, 4			# 7: 'addi' takes 3 operands
	addi	3, %f4, 1		# 10: 'addi' needs a general register as operand 2
	addi	3, 4, %r5		# 13: 'addi' needs an immediate as operand 3
	add	3, 32, 4		# 9: 'add' needs a general register as operand 2
	fadd	1, r2, 3		# 10: 'fadd' needs a floating-point register as operand 2
	cmpw	cr8, 3, 4		# 7: 'cmpw' needs a condition register field as operand 1
	crand	0, 1, 4*cr8		# 14: 'crand' needs a condition register bit as operand 3
	lwz	3, 8			# 9: 'lwz' needs a memory operand 'offset(base)' as operand 2
	lwz	3, 32768(4)		# 9: immediate 32768 is out of range [-32768, 32767]
	lwzu	3, 4(0)			# 10: 'lwzu' cannot update r0
	rlwinm	3, 4, 32, 0, 31		# 15: immediate 32 is out of range [0, 31]
	b	2			# 4: branch target 2 does not fit the instruction
	b+	.			# 4: only a conditional branch takes a prediction
	addi	3, 4, name@pcrel	# 18: unknown relocation specifier '@pcrel'
	addi	3, 4, 4@sda21		# 13: a small-data operator needs a symbol
	rlwinm	3, 4, name, 0, 31	# 15: operand 3 of 'rlwinm' needs a value that is known now
	bogus	3			# 2: unknown instruction 'bogus'
	bdnzctr				# 2: unknown instruction 'bdnzctr'
	bdnz	cr1, .			# 2: 'bdnz' takes a target
	bt	.			# 2: 'bt' takes a condition bit and a target
	beq	cr8, .			# 6: expected a condition register field
	bf	32, .			# 5: expected a condition register bit
	ps_add	1, 2, 3			# 2: instruction 'ps_add' needs a CPU with paired
""",
    "features -march=601": r"""
	fsel	1, 2, 3, 4		# 2: instruction 'fsel' needs a CPU with fp-graphics
	dcbz_l	3, 4			# 2: instruction 'dcbz_l' needs a CPU with paired
""",
    "features -march=750 -mno-hard-float": r"""
	fadd	1, 2, 3			# 2: instruction 'fadd' needs a CPU with hard-float
""",
    "layout -march=750": r"""
near:	bdnz	far			# 12: the branch target is out of range
	beq	near + 2		# 6: the target of a branch is not word aligned
	li	3, far - near		# 8: immediate 32772 is out of range [-32768, 32767]
	.space	32760
far:
""",
}
for number, (title, text) in enumerate(ASSEMBLER.items()):
    label, *options = title.split()
    source = work / f"{label}{number}.s"
    lines = [line for line in text.splitlines() if line]
    source.write_text("\n".join(line.split("# ")[0].rstrip() for line in lines) + "\n")
    expected = [f"{source}:{i}:{m[1]}: error: {m[2]}" for i, line in enumerate(lines, 1)
                if (m := re.search(r"# (\d+): (.*)", line))]
    result = subprocess.run([assembler, "-target", "powerpc-none-eabi", *options, source, "-o", work / "out.o"],
                            capture_output=True, text=True)
    reported = [line for line in result.stderr.splitlines() if ": error: " in line]
    if result.returncode == 0 or reported != expected:
        for i in range(max(len(expected), len(reported))):
            pair = expected[i:i + 1], reported[i:i + 1]
            if pair[0] != pair[1]:
                wrong.append(f"{title}: expected {pair[0]}\n    but as reported {pair[1]}")

START = "\t.globl _start\n_start:\n"
LINKER = {
    "far": (START + "\tbeq far\n\t.section .far, \"ax\"\nfar:\tblr\n",
            "SECTIONS { .text 0x10000 : { *(.text) } .far 0x4000000 : { *(.far) } }",
            ["R_PPC_REL14 against '.far' out of range: 67043328 is not in [-32768, 32764]"]),
    "unaligned": (START + "\tb elsewhere\n", "elsewhere = 0x10002; SECTIONS { .text 0x10000 : { *(.text) } }",
                  ["R_PPC_REL24 against 'elsewhere': 0x2 is not a multiple of 4"]),
    "plain": (START + "\tlwz 3, value@sda21(0)\n\t.data\nvalue:\t.long 1\n", None,
              ["R_PPC_EMB_SDA21 against '.data' refers to a symbol outside the small data sections"]),
    "large": (START + "\tlwz 3, value@sda21(0)\n\t.section .sdata\n\t.space 65536\nvalue:\t.long 1\n", None,
              ["R_PPC_EMB_SDA21 against '.sdata+0x10000' out of range: 32768 is not in [-32768, 32767]"]),
    "halfword": (START + "\tli 3, _start\n", None, ["R_PPC_ADDR16 against '_start' out of range: 268435540 is not in [-32768, 65535]"]),
    "undefined": (START + "\tbl missing\n", None, ["undefined reference to 'missing'"]),
}
for label, (text, script, messages) in LINKER.items():
    source, unit, layout = work / f"{label}.s", work / f"{label}.o", work / f"{label}.ld"
    source.write_text(text)
    subprocess.run([assembler, "-target", "powerpc-none-eabi", source, "-o", unit], check=True)
    if script:
        layout.write_text(script)
    result = subprocess.run([linker, unit, *(["-T", layout] if script else []), "-o", work / label],
                            capture_output=True, text=True)
    reported = [line for line in result.stderr.splitlines() if "error: " in line]
    if result.returncode == 0 or len(reported) != len(messages) or any(m not in r for m, r in zip(messages, reported)):
        wrong.append(f"{label}: expected {messages}\n    but ld reported {reported or result.stderr!r}")
if wrong:
    sys.exit("\n".join(wrong))
print("all rejected as expected")
