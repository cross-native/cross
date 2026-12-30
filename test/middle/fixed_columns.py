# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loop over the rows of a matrix steps a pointer through a fixed column instead of forming the address of each row."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
source = Path(__file__).with_suffix(".x")
# The target, and the most instructions of a pass of the innermost loops.
target, limits = {
    "x86_64": (["x86_64-linux-gnu"], {"multiply": 8, "rotate": 14}),
    "aarch64": (["aarch64-linux-gnu"], {"multiply": 6, "rotate": 10}),
    "arm": (["armv7-linux-gnueabihf"], {"multiply": 7, "rotate": 10}),
    "mips": (["mips-elf", "-mprofile=vr4300-o32"], {"multiply": 9, "rotate": 16}),
    "powerpc": (["powerpc-linux-gnu"], {"multiply": 5, "rotate": 14}),
}[arch]


def innermost(lines):
    """The instructions of the shortest loop: a label up to a branch back to it."""
    places, code, best = {}, 0, None
    for line in lines:
        if label := re.match(r"(\S+):", line):
            places[label[1]] = code
        elif re.match(r"\s+[a-z]", line):
            code += 1
            back = re.match(r"\s+(b\w*|j\w+|cbn?z)\b.*?([.\w]+)$", line.split("//")[0].rstrip())
            if back and back[2] in places:
                size = code - places[back[2]] + (arch == "mips")
                best = min(best or size, size)
    return best


text = subprocess.check_output([cc, "-target", *target, "-O2", "-fno-eval-calls", "-fno-unroll-loops",
                                "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
for name, limit in limits.items():
    body = re.search(rf"^{name}:\n(.*?)^\.(size|end) {name}\b", text, re.M | re.S)[1]
    found = innermost(body.splitlines())
    assert found and found <= limit, (name, found, body)
