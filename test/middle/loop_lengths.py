#!/usr/bin/env python3
# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""loop_lengths.py CC ARCH: how many instructions a pass of each loop takes, how many of them scale or add an
index, and how many a function has where the entry of a loop that may be empty counts."""
import re
import subprocess
import sys
from pathlib import Path

cc, arch = sys.argv[1:]
FLAGS, SCALE = {
    "mips": (["-mprofile=vr4300-o32"], r"\bd?sll\b"),
    "powerpc": (["-mprofile=powerpc-eabi"], r"\b(rlwinm|mulli|\w+x) "),
    "aarch64": (["-target", "aarch64-unknown-linux-gnu"], r"\b(lsl|uxtw|sxtw)\b"),
    "x86_64": (["-target", "x86_64-unknown-linux-gnu"], r"\bshlq?\b"),
}[arch]
# The longest pass and its scales, by function.
LOOPS = {
    # A sum's or a hash's own product by three may shift once.
    "address_rows": {"row_sum": {"mips": (5, 0), "powerpc": (5, 0)}, "row_product": {"mips": (12, 0), "powerpc": (10, 0)},
                     "every_second": {"mips": (7, 1), "powerpc": (5, 1)}},
    "loop_shapes": {"copy": {"mips": (6, 0), "powerpc": (5, 0), "aarch64": (4, 0), "x86_64": (7, 0)},
                    "sum": {"mips": (5, 0), "powerpc": (3, 0), "aarch64": (5, 0), "x86_64": (4, 0)},
                    "count_after": {"mips": (5, 0)}, "last_index": {"mips": (6, 0), "powerpc": (5, 0)},
                    "fixed_sum": {"mips": (5, 0)},
                    "cap": {"mips": (7, 0), "powerpc": (7, 0), "x86_64": (5, 0)}},
}
FUNCTIONS = {
    "address_rows": {"signed_sum": {"mips": 11, "powerpc": 10}, "signed_between": {"mips": 18, "powerpc": 17}},
    "loop_shapes": {"downward": {"mips": 10}, "upward": {"mips": 11}},
}


def body(assembly, name):
    """The instructions and labels of a function."""
    text = re.search(rf"^{name}:\n(.*?)^\.(?:size|end) {name}\b", assembly, re.M | re.S)[1]
    return [line.strip() for line in text.splitlines() if re.match(r"\s+[a-z]|\.L[\w.]+:", line)]


def loops(lines):
    """The instructions of each loop, from the target of a backward branch to the branch and its delay slot."""
    labels = {line[:-1]: at for at, line in enumerate(lines) if line.endswith(":")}
    for at, line in enumerate(lines):
        target = re.search(r"\.L[\w.]+$", line)
        if target and labels.get(target[0], at) < at:
            last = at + 2 if arch == "mips" else at + 1
            found = [text for text in lines[labels[target[0]]:last] if not text.endswith(":")]
            # A jump back to a shared return is no loop.
            if found[0] not in ("blr", "ret", "retq", "jr\t$ra"):
                yield found


for source, functions in LOOPS.items():
    assembly = subprocess.run([cc, *FLAGS, "-O2", "-fno-unroll-loops", "-fno-peel-loops", "-fno-tree-loop-vectorize",
                               "-S", Path(__file__).with_name(f"{source}.x"), "-o", "-"],
                              capture_output=True, text=True, check=True).stdout
    for name, limits in functions.items():
        if arch in limits:
            length, scales = limits[arch]
            found = list(loops(body(assembly, name)))
            assert len(found) == 1 and len(found[0]) <= length, (name, found)
            assert sum(bool(re.search(SCALE, text)) for text in found[0]) == scales, (name, found)
    for name, limits in FUNCTIONS[source].items():
        if arch in limits:
            code = [text for text in body(assembly, name) if not text.endswith(":")]
            assert len(code) <= limits[arch], (name, code)
            if arch == "powerpc":
                assert any(text.startswith("bdnz") for text in code), (name, code)
