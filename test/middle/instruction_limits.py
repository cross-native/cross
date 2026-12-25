#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""instruction_limits.py CC TARGET SOURCE: how many instructions functions of SOURCE take at -O2, and which."""
import re
import subprocess
import sys
from pathlib import Path

cc, target, source = sys.argv[1:4]
OPTIONS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-none-elf"],
    "vr4300": ["-mprofile=vr4300-o32"],
    "mips32r2": ["-target", "mips-unknown-elf", "-march=mips32r2"],
    "powerpc": ["-target", "powerpc-unknown-elf"],
}[target]
# For each function, the most instructions besides the return and an empty
# delay slot, and mnemonics that must be among them: `NAME*N` exactly N times.
LIMITS = {
    ("forwarded_constants", "x86_64"): "add_twice 1 movl, add_through 1 movl, members 3 movl, around_branch 5, decides 2 movl",
    ("forwarded_constants", "aarch64"): "add_twice 3 ldr*0, add_through 2 ldr*0, members 6 ldr*0, decides 4 ldr*0",
    ("forwarded_constants", "vr4300"): "add_twice 3 lw*0, add_through 2 lw*0, decides 4 lw*0",
}[Path(source).stem, target]

text = subprocess.run([cc, *OPTIONS, "-O2", "-fno-eval-calls", "-S", source, "-o", "-"],
                      capture_output=True, text=True, check=True).stdout
failures = []
for limit in LIMITS.split(","):
    name, most, *wanted = limit.split()
    body = re.search(rf"^{name}:\n(.*?)^\s*\.(?:size|end)\s+{name}\b", text, re.M | re.S)[1]
    words = [line.split()[0] for line in body.splitlines() if re.match(r"\s+[a-z]", line)]
    kept = [word for word in words if word not in ("retq", "ret", "blr", "jr", "nop")]
    counts = [(word.partition("*")[0], word.partition("*")[2]) for word in wanted]
    if len(kept) + body.count("\t.word") > int(most) or any(
            kept.count(word) != int(times) if times else word not in kept for word, times in counts):
        failures.append(f"{name}: at most {most} {' '.join(wanted)}\n{body}")
print(*failures, sep="\n")
sys.exit(bool(failures))
