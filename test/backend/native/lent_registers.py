# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loop reads its values from registers while those of other loops wait in memory."""
import os
import re
import subprocess
import sys
from pathlib import Path

cc, source, arch = sys.argv[1:]
TARGETS = {"aarch64": [("aarch64-none-elf",)], "powerpc": [("powerpc-none-eabi",)],
           "x86_64": [("x86_64-unknown-linux-gnu",), ("x86_64-unknown-linux-gnu", "-march=x86-64-v3")],
           "mips": [("mips-unknown-linux-gnu", "-march=" + cpu, "-mabi=32") for cpu in ("mips32r2", "vr4300")],
           "arm": [("armv7-none-eabi",), ("armv7-none-eabi", "-mthumb"), ("armv6k-none-eabi",), ("thumbv7m-none-eabi",)]}[arch]
FRAME = {"aarch64": r"\[sp\b", "arm": r"\[r13\b", "powerpc": r"\(%?r1\)",
         "x86_64": r"\(%rsp\b", "mips": r"\(\$(?:sp|29)\)"}[arch]
kernel = "narrow" if arch in ("arm", "x86_64") else "wide"


def loops(target, level, kernel=kernel, *options):
    """The instructions of each innermost loop."""
    text = subprocess.check_output([cc, "-target", *target, level, *options, "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    lines = re.search(rf"^{kernel}:\n(.*?)^\s*\.size", text, re.M | re.S)[1].split("\n")
    labels = {line[:-1]: at for at, line in enumerate(lines) if line.endswith(":")}
    spans = [(labels[word], at) for at, line in enumerate(lines) if line.startswith("\t")
             for word in re.findall(r"[.\w]+", line) if labels.get(word, at) < at]
    inner = [a for a in spans if not any(b != a and a[0] <= b[0] and b[1] <= a[1] for b in spans)]
    return ["\n".join(lines[first:last + 1]) for first, last in inner]


if arch == "arm":
    off = ("tree-cfg-cleanup", "peel-loops", "tree-loop-rotate", "cprop-registers", "machine-combine")
    subprocess.check_call([cc, "-target", "armv6k-none-eabi", "-O2", *("-fno-" + name for name in off), *(f"-ffixed-r{n}" for n in range(7, 11)),
                           "-fcheck-machine-writes", "-S", Path(source).with_name("lent_names.x"), "-o", os.devnull])

for target in TARGETS:
    for level in ("-O2", "-O3"):
        found = loops(target, level, kernel, "-fno-unroll-loops")
        assert len(found) == 2, (target, level, len(found))
        # An unrolled loop needs its values more than the passes it leaves over.
        for body in [*found, max(loops(target, level), key=lambda body: len(re.findall("mul|mla|madd", body)))]:
            assert not re.search(FRAME, body), (target, level, body)
        if arch == "x86_64":
            # Values first read by the second loop no longer need a
            # save and restore at each call in the first.
            called = loops(target, level, "called")
            assert len(called) >= 2 and len(re.findall(FRAME, called[0])) <= 2, (target, level)
