#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""address_rows.py CC SOURCE ARCH: loops over a row or every few elements step one pointer.

No pass scales an index or adds the row's start.
"""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
TARGETS = {
    "mips": (["-mprofile=vr4300-o32"], r"\b(sll|dsll)\b", 5, 12, 7),
    "powerpc": (["-mprofile=powerpc-eabi"], r"\b(rlwinm|mulli|\w+x) ", 5, 10, 5),
}
flags, scaled, sum_length, product_length, stride_length = TARGETS[arch]


def loops(assembly, name):
    """The instructions of each loop, from the target of a backward branch to the branch and its delay slot."""
    body = re.search(rf"^{name}:\n(.*?)^\.(?:size|end) {name}\b", assembly, re.M | re.S)[1]
    lines = [line.strip() for line in body.splitlines() if re.match(r"\s+[a-z]|\.L[\w.]+:", line)]
    labels = {line[:-1]: at for at, line in enumerate(lines) if line.endswith(":")}
    for at, line in enumerate(lines):
        target = re.search(r"\.L[\w.]+$", line)
        if target and labels.get(target[0], at) < at:
            last = at + 2 if arch == "mips" else at + 1
            found = [text for text in lines[labels[target[0]]:last] if not text.endswith(":")]
            # A jump back to a shared return is no loop.
            if found[0] not in ("blr", "jr\t$ra"):
                yield found


assembly = subprocess.run([cc, *flags, "-O2", "-fno-unroll-loops", "-fno-peel-loops", "-S", source, "-o", "-"],
                          capture_output=True, text=True, check=True).stdout
for name, length, scales in ("row_sum", sum_length, 0), ("row_product", product_length, 0), \
                            ("every_second", stride_length, 1):
    found = list(loops(assembly, name))
    assert len(found) == 1 and len(found[0]) <= length, (name, found)
    # The sum's product by three takes the one shift that strides leave.
    assert sum(bool(re.search(scaled, text)) for text in found[0]) == scales, (name, found)
