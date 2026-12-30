# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A test of comparisons joined by &, | and ! makes no integers of them where the target can chain compares or selects by branches, and no target
extends a value of 0 or 1. A part that a loop does not change has a branch of its own."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
target = {"aarch64": ["aarch64-linux-gnu"], "arm": ["armv7a-linux-gnueabihf"], "mips": ["mips-elf", "-mprofile=vr4300-o32"],
          "powerpc": ["powerpc-linux-gnu"], "x86_64": ["x86_64-linux-gnu"]}[arch]
text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
tests = ("both", "either", "neither", "three", "named")
extensions = {"aarch64": r"uxt[bh]|and\s.*#0xff", "arm": r"uxt[bh]|lsls?|and\s.*#255", "mips": r"andi|sll", "powerpc": r"rlwinm\.?\s.*,24,31", "x86_64": r"movzbl"}[arch]
integers = {"aarch64": r"cset", "arm": r"mov(hi|ls|eq|ne|cc|cs)\s\w+,#0", "mips": r"xor", "powerpc": r"cntlzw|subfe", "x86_64": r"set\w+"}[arch]
loops = ("fixed_part", "inner_part", "ending")
for name in re.findall(r"runtime_only\]\] global \w+ (\w+)", source.read_text()):
    body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
    if name in loops or (name in tests and arch in ("arm", "powerpc")):
        assert not re.search(rf"^\t({integers})\b", body, re.M), body
    if name in loops:
        continue
    if name in tests or arch != "x86_64":
        assert not re.search(rf"^\t({extensions})", body, re.M), body
    if arch == "aarch64" and name in tests:
        assert "ccmp" in body and "cset" not in body, body
    if arch == "arm" and name in tests:  # The parameters stay where they arrive.
        assert not re.search(r"^\tmov r\d+,r", body, re.M), body
    if arch == "arm" and name in ("value", "union_value"):
        guard = "hi" if name == "value" else "ls"
        assert re.search(rf"^\tcmp{guard}\b", body, re.M), body
        assert len(re.findall(r"^\tmov(hi|ls)\b", body, re.M)) == 2, body
    if name == "impossible":
        assert not re.search(r"^\t(cmpl?|c?set|slt|subfc|and)", body, re.M), body
