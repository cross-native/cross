# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""A store through a pointer leaves an object known whose address nothing holds."""
import re
import subprocess
import sys

cc, source, arch = sys.argv[1:]
FLAGS = {
    "x86_64": ["-target", "x86_64-unknown-linux-gnu"],
    "aarch64": ["-target", "aarch64-linux-gnu"],
    "mips": ["-mprofile=vr4300-o32"],
}
# Loads that name no stack slot: on x86-64 any operand in memory that is not the last one.
LOAD = {
    "x86_64": r"^\t(?!lea)\w+\t(?:[^\n,(]*\((?!%rsp)%[^)]*\)|__cross\w+[^\n,]*|\w+\(%rip\)), %",
    "aarch64": r"^\tldr[bh]? (?![^\n]*\[sp)",
    "mips": r"^\tl(?:[wdhb]u?|[wd]c1)\t(?![^\n]*\(\$sp\))",
}


def loads(*flags):
    """The number of loads of each function that names it."""
    text = subprocess.check_output([cc, "-S", "-O2", "-fno-eval-calls", *FLAGS[arch], *flags, source, "-o", "-"],
                                   text=True)
    bodies = re.findall(r"^((?:once|twice)_\w+):\n(.*?)^\.size", text, re.M | re.S)
    counts = {name: len(re.findall(LOAD[arch], body, re.M)) for name, body in bodies}
    counts["twice_listed"] -= 1  # The pointer itself comes from the list.
    return counts


found = loads()
assert len(found) == 13, found
assert all(count == 1 for name, count in found.items() if name.startswith("once_")), found
assert all(count == 2 for name, count in found.items() if name.startswith("twice_")), found
kept = loads("-fno-ipa-reference-addressable")
assert all(count == 2 for count in kept.values()), kept
