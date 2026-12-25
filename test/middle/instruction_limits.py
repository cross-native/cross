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
    ("returned_selects", "x86_64"): """lesser 3 cmovll, ten_or_twenty 4 cmovll, order 5 cmpl*1, sign_early 5 testl*1,
        absolute 4 maxss, absolute_greater 4 maxss, absolute_long 4 maxsd, negative 4 minss, negative_greater 4 minss""",
    ("returned_selects", "aarch64"): """lesser 2 csel, lesser_next 2 csinc, ten_or_twenty 4 csel, nine_or_eight 3 cinc,
        one_or 2 csinc, ones_or 2 csinv, one_or_long 2 csinc""",
    ("returned_selects", "vr4300"): "nine_or_eight 2 slt",
    ("inferred_calls", "x86_64"): """twice_computed 8 call*1, twice_looked_up 9 call*1, twice_in_branches 16 call*2,
        twice_global 8 call*1, changed_global 14 call*3, stored_global 14 call*2, twice_through 8 call*1,
        changed_through 16 call*2, twice_counted 12 call*2""",
    ("inferred_calls", "vr4300"): "twice_computed 11 jal*1, twice_looked_up 15 jal*1, changed_global 24 jal*3",
    ("inferred_calls", "aarch64"): "twice_computed 4 bl*1, twice_looked_up 8 bl*1, changed_global 12 bl*3, changed_through 14 bl*2",
    ("unwritten_objects", "x86_64"): "folded_number 1 leal, folded_element 1 movl, read_written 1, read_later 6, read_kept 1",
    ("unwritten_objects", "aarch64"): "folded_number 1 add, folded_element 1 movz, folded_real 2 fmov, read_written 2 ldr",
    ("unwritten_objects", "vr4300"): "folded_element 1 li, read_written 2 lw",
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
