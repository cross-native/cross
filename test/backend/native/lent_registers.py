# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A loop reads its values from registers while those of other loops wait in memory."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGETS = {"aarch64": [("aarch64-none-elf",)], "powerpc": [("powerpc-none-eabi",)],
           "arm": [("armv7-none-eabi",), ("armv7-none-eabi", "-mthumb"), ("armv6k-none-eabi",), ("thumbv7m-none-eabi",)]}[arch]
FRAME = {"aarch64": r"\[sp\b", "arm": r"\[r13\b", "powerpc": r"\(%?r1\)"}[arch]
kernel = "narrow" if arch == "arm" else "wide"


def loops(target, level):
    """The instructions of each innermost loop."""
    text = subprocess.check_output([cc, "-target", *target, level, "-fcheck-machine-writes", "-S", source, "-o", "-"], text=True)
    lines = re.search(rf"^{kernel}:\n(.*?)^\s*\.size", text, re.M | re.S)[1].split("\n")
    labels = {line[:-1]: at for at, line in enumerate(lines) if line.endswith(":")}
    spans = [(labels[word], at) for at, line in enumerate(lines) if line.startswith("\t")
             for word in re.findall(r"[.\w]+", line) if labels.get(word, at) < at]
    inner = [a for a in spans if not any(b != a and a[0] <= b[0] and b[1] <= a[1] for b in spans)]
    return ["\n".join(lines[first:last + 1]) for first, last in inner]


for target in TARGETS:
    for level in ("-O2", "-O3"):
        found = loops(target, level)
        assert len(found) == 2, (target, level, len(found))
        for body in found:
            assert not re.search(FRAME, body), (target, level, body)
