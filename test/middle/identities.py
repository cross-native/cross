# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Operands that cancel, absorb or complete each other leave a constant, an operand, or one operation."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "mips": ["mips-elf", "-mprofile=vr4300-o32"], "powerpc": ["powerpc-linux-gnu"]}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"], text=True)
one = {"negate_difference", "add_minus", "subtract_minus"}
simple = {"ret", "jr", "blr", "nop", "mov", "movz", "movn", "move", "mr", "li"}
narrowing = {"and", "andi", "rlwinm", "clrlwi", "uxtb"}
for name in re.findall(r"runtime_only\]\] global \w+ (\w+)", source.read_text()):
    body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
    code = [line.split()[0] for line in re.findall(r"^\t([a-z].*)", body, re.M)]
    work = [op for op in code if op not in simple and not (name == "narrow" and op in narrowing)]
    assert len(work) == (name in one), body
